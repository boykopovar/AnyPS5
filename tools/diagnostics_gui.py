import json
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
from tkinter import filedialog, ttk
from tkinter.scrolledtext import ScrolledText
import webbrowser

import diagnostic_engine as engine


class Window:
    def __init__(self, root):
        self.root = root
        root.title("AnyPS5 Diagnostics")
        root.geometry("1080x720")
        self.child = None
        self.closing = False
        self.inbox = queue.Queue()
        self.report = {}
        self.tools = []
        self.path = tk.StringVar()
        self.filter = tk.StringVar()
        self.status = tk.StringVar(value="Open a trace, summary, memory log or run report")
        self.full = tk.BooleanVar(value=False)
        self.safe = tk.BooleanVar(value=True)
        self.fields = {}
        setup = ttk.LabelFrame(root, text="Record a relinked executable • Stop terminates the launched process")
        setup.pack(fill="x", padx=8, pady=5)
        for index, name in enumerate(("Executable", "Working directory", "Output (new)", "Arguments (JSON array)")):
            row, col = divmod(index, 2)
            value = self.fields[name] = tk.StringVar()
            ttk.Label(setup, text=name).grid(row=row, column=col * 3, sticky="w")
            ttk.Entry(setup, textvariable=value).grid(row=row, column=col * 3 + 1, sticky="ew")
            setup.columnconfigure(col * 3 + 1, weight=1)
            if index != 3:
                picker = (filedialog.askopenfilename, filedialog.askdirectory, filedialog.asksaveasfilename)[index]
                ttk.Button(setup, text="…", width=3, command=lambda v=value, p=picker: v.set(p() or v.get())).grid(
                    row=row, column=col * 3 + 2)
        bar = ttk.Frame(setup)
        bar.grid(row=2, columnspan=6, sticky="ew", pady=4)
        self.profile = ttk.Combobox(bar, values=list(engine.PROFILES), state="readonly", width=13)
        self.profile.current(0)
        self.profile.pack(side="left")
        for key, default in (("Delay", "0"), ("Seconds / frames", "30"), ("Timeout s", "120"), ("Budget ms", "")):
            ttk.Label(bar, text=key).pack(side="left", padx=5)
            value = self.fields[key] = tk.StringVar(value=default)
            ttk.Entry(bar, textvariable=value, width=8).pack(side="left")
        self.buttons(bar, [("Check setup", lambda: self.launch(True)), ("Launch and Record", self.launch), ("Stop / Cancel", self.cancel)])
        line = self.row()
        ttk.Entry(line, textvariable=self.path).pack(side="left", fill="x", expand=True)
        self.buttons(line, [("Open file", lambda: self.open(False)), ("Open folder", lambda: self.open(True)),
                            ("Analyze", self.analyze), ("Compare file", lambda: self.compare(False)),
                            ("Compare folder", lambda: self.compare(True)), ("Timeline", self.timeline)])
        line = self.row()
        self.buttons(line, [("Refresh", lambda: self.start("discover")), ("Export JSON", self.export),
                            ("Copy AI Summary", self.summary), ("Copy selected", self.copy_row),
                            ("Copy function", lambda: self.copy_row(True))])
        ttk.Checkbutton(line, text="Sanitize exports", variable=self.safe).pack(side="left")
        ttk.Checkbutton(line, text="All analysis rows", variable=self.full).pack(side="left")
        ttk.Label(line, text="Filter").pack(side="left", padx=5)
        ttk.Entry(line, textvariable=self.filter).pack(fill="x", expand=True)
        line = self.row()
        ttk.Label(line, text="Evidence").pack(side="left")
        self.section = ttk.Combobox(line, values=["all", *engine.SECTIONS], state="readonly", width=18)
        self.section.current(0)
        self.section.pack(side="left", padx=5)
        self.section.bind("<<ComboboxSelected>>", lambda _: self.show_section())
        self.buttons(line, [("Open output folder", self.open_output)])
        ttk.Label(line, text="Double-click any result row for details. Additional tools are inspection only.").pack(side="left")
        line = self.row()
        self.topic = ttk.Combobox(line, values=["auto", *engine.WORKFLOWS], state="readonly", width=18)
        self.topic.current(0)
        self.topic.pack(side="left")
        self.buttons(line, [("Guide", self.show_guide)])
        self.step = ttk.Combobox(line, state="readonly", width=20)
        self.step.pack(side="left", padx=5)
        self.buttons(line, [("View evidence", self.run_guide_step)])
        self.tabs = ttk.Notebook(root)
        self.tabs.pack(fill="both", expand=True, padx=8, pady=5)
        self.overview = self.viewer("Overview")
        self.table = self.grid("Findings", ("severity", "subject", "evidence", "source"))
        self.details = self.viewer("Evidence")
        self.extra = self.grid("Additional Diagnostics", ("name", "status", "description", "parameters"))
        self.raw = self.viewer("Raw JSON")
        self.guide = self.viewer("Guide")
        self.filter.trace_add("write", lambda *_: self.populate())
        self.progress = ttk.Progressbar(root, mode="indeterminate")
        self.progress.pack(fill="x", padx=8)
        ttk.Label(root, textvariable=self.status).pack(anchor="w", padx=8, pady=5)
        root.protocol("WM_DELETE_WINDOW", self.close)
        self.start("discover")

    def row(self):
        line = ttk.Frame(self.root)
        line.pack(fill="x", padx=8, pady=2)
        return line

    def buttons(self, parent, actions):
        for label, action in actions:
            ttk.Button(parent, text=label, command=action).pack(side="left", padx=2)

    def viewer(self, name):
        frame = ttk.Frame(self.tabs)
        self.tabs.add(frame, text=name)
        view = ScrolledText(frame, wrap="word", font="TkFixedFont", state="disabled")
        view.pack(fill="both", expand=True)
        return view

    def grid(self, name, columns):
        frame = ttk.Frame(self.tabs)
        self.tabs.add(frame, text=name)
        tree = ttk.Treeview(frame, columns=columns, show="headings")
        tree.data = {}
        tree.order = None
        scroll = ttk.Scrollbar(frame, command=tree.yview)
        scroll.pack(side="right", fill="y")
        tree.configure(yscrollcommand=scroll.set)
        tree.pack(fill="both", expand=True)
        for column in columns:
            tree.heading(column, text=column.title(), command=lambda c=column: self.sort(tree, c))
        tree.bind("<Double-1>", self.show_selection)
        tree.bind("<Control-c>", lambda _: self.copy_row())
        return tree

    def sort(self, tree, column=None):
        if column is not None:
            tree.order = column, tree.order == (column, False)
        if tree.order is None:
            return
        column, reverse = tree.order
        keys = sorted(tree.get_children(), key=lambda k: str(tree.data[k].get(column, "")), reverse=reverse)
        tree.set_children("", *keys)

    def populate(self):
        query = self.filter.get().casefold()
        for tree, rows in ((self.table, self.report.get("findings", [])), (self.extra, self.tools)):
            selected = {id(tree.data[k]) for k in tree.selection()}
            focused = tree.data.get(tree.focus())
            tree.delete(*tree.get_children())
            tree.data = {}
            columns = tree["columns"]
            for row in rows:
                values = [str(row.get(c, "")) for c in columns]
                if query and not any(query in value.casefold() for value in values):
                    if query not in json.dumps(row, ensure_ascii=False).casefold():
                        continue
                key = tree.insert("", "end", values=[value[:500] for value in values])
                tree.data[key] = row
                if id(row) in selected:
                    tree.selection_add(key)
                if row is focused:
                    tree.focus(key)
            self.sort(tree)

    def selection(self):
        if self.tabs.index("current") == 2:
            return getattr(self, "evidence_rows", [])
        tree = self.extra if self.tabs.index("current") == 3 else self.table
        return [tree.data[k] for k in tree.selection()]

    def show_selection(self, event=None):
        if event is not None:
            tree = event.widget
            key = tree.identify_row(event.y)
            if not key or tree.identify_region(event.x, event.y) != "cell":
                return
            tree.selection_set(key)
            tree.focus(key)
        self.evidence_rows = self.selection()
        self.display(self.details, self.evidence_rows)
        self.tabs.select(2)

    def display(self, widget, data):
        widget.configure(state="normal")
        widget.delete("1.0", "end")
        text = json.dumps(data, indent=2, ensure_ascii=False)
        limit = 250_000
        if len(text) > limit:
            text = f"Showing the first {limit:,} of {len(text):,} characters.\n\n{text[:limit]}"
        widget.insert("end", text)
        widget.configure(state="disabled")

    def copy(self, data):
        self.root.clipboard_clear()
        self.root.clipboard_append(json.dumps(engine.sanitize(data) if self.safe.get() else data, ensure_ascii=False))
        self.status.set("Copied JSON")

    def copy_row(self, function=False):
        if self.tabs.index("current") not in (1, 2, 3):
            return
        rows = self.selection()
        if rows:
            self.copy([x.get("evidence", {}).get("name", x.get("subject", x.get("name"))) for x in rows] if function else rows)

    def export(self):
        data = self.tools if self.tabs.index("current") == 3 else self.report
        if not data:
            self.status.set("No current data to export")
            return
        path = filedialog.asksaveasfilename(defaultextension=".json")
        if path:
            try:
                with open(path, "x", encoding="utf8") as stream:
                    json.dump(engine.sanitize(data) if self.safe.get() else data, stream, indent=2)
                self.status.set("Exported " + path)
            except OSError as error:
                self.status.set(str(error))

    def show_section(self):
        self.evidence_rows = []
        key = self.section.get()
        if key == "all":
            data = self.report
        elif key == "findings":
            data = self.report.get(key)
        else:
            data = {x["artifact"]: x[key] for x in self.report.get("artifacts", []) if key in x}
        self.display(self.details, data or {"unavailable": key})
        self.tabs.select(2)

    def open_output(self):
        for value in (self.fields["Output (new)"].get(), self.path.get()):
            if not value:
                continue
            folder = Path(value).resolve()
            if folder.is_file():
                folder = folder.parent
            if folder.is_dir():
                webbrowser.open(folder.as_uri())
                return
        self.status.set("Choose an existing capture or record a new one first")

    def open(self, folder):
        if self.child:
            self.status.set("Operation in progress. Cancel or wait for completion.")
            return
        path = filedialog.askdirectory() if folder else filedialog.askopenfilename()
        if path:
            self.path.set(path)
            self.analyze()

    def budget(self):
        value = self.fields["Budget ms"].get()
        return ["--budget-ms", value] if value else []

    def analyze(self):
        if self.path.get():
            self.start("analyze", self.path.get(), *self.budget(), *(["--full"] if self.full.get() else []))

    def summary(self):
        if not self.report.get("omitted") and getattr(self, "analyzed", None) == (self.path.get(), self.budget()):
            self.copy(engine.bounded(engine.overview(self.report), 3))
        elif self.path.get():
            self.start("summary", self.path.get(), *self.budget())

    def compare(self, folder):
        path = filedialog.askdirectory() if folder else filedialog.askopenfilename()
        if path and self.path.get():
            self.start("compare", self.path.get(), path, *self.budget(), *(["--full"] if self.full.get() else []))

    def timeline(self):
        path = filedialog.asksaveasfilename(defaultextension=".html")
        if path and self.path.get() and Path(path).suffix.lower() == ".html":
            self.start("timeline", self.path.get(), "--output", path)

    def show_guide(self):
        if not self.path.get():
            self.status.set("Open a report or capture first.")
            return
        if self.child:
            self.status.set("Wait for the current operation.")
            return
        self.guide_input = self.path.get(), self.budget()
        self.step.set("")
        self.step.configure(values=[])
        topic = [] if self.topic.get() == "auto" else [self.topic.get()]
        self.start("guide", *topic, "--input", self.path.get(), *self.budget())

    def run_guide_step(self):
        section = self.step.get()
        if section not in engine.SECTIONS:
            self.status.set("Run Guide and choose an available section.")
            return
        if self.guide_input != (self.path.get(), self.budget()):
            self.status.set("Input changed. Run Guide again.")
            return
        self.start("analyze", self.path.get(), "--section", section, *self.budget())

    def launch(self, check=False):
        values = {k: v.get() for k, v in self.fields.items()}
        try:
            args = json.loads(values["Arguments (JSON array)"] or "[]")
            if not isinstance(args, list) or not all(isinstance(x, str) for x in args):
                raise ValueError("Expected an array of strings")
            if any("\x00" in arg for arg in args):
                raise ValueError("Arguments cannot contain a null character")
            if not values["Executable"] or not values["Output (new)"]:
                raise ValueError("Select an executable and a new output directory")
        except ValueError as error:
            self.status.set(str(error))
            return
        cwd = values["Working directory"]
        self.start("readiness" if check else "capture", "--exe", values["Executable"], "--output", values["Output (new)"],
                   "--profile", self.profile.get(), "--delay", values["Delay"], "--duration", values["Seconds / frames"],
                   "--timeout", values["Timeout s"], *(["--cwd", cwd] if cwd else []), *("--arg=" + x for x in args))

    def start(self, command, *args):
        if self.child:
            self.status.set("Operation in progress. Cancel or wait for completion.")
            return
        self.operation = "guide-section" if command == "analyze" and "--section" in args else command
        self.source = (args[0], [arg for arg in args[1:] if arg != "--full"]) if command == "analyze" else None
        if self.operation == "analyze":
            self.step.set("")
            self.step.configure(values=[])
            self.display(self.guide, {})
        if self.operation in ("analyze", "compare") and not getattr(self, "automatic", False):
            self.analyzed = None
            self.report = {}
            self.tools = [x for x in self.tools if x["status"] != "output"]
            self.evidence_rows = []
            self.populate()
            self.display(self.details, {})
            self.display(self.overview, {})
            self.display(self.raw, {})
        self.temp = tempfile.TemporaryDirectory()
        self.signal = Path(self.temp.name) / "cancel"
        if command == "capture":
            self.destination = args[3]
            args = (*args, "--cancel-file", str(self.signal))
        try:
            self.child = subprocess.Popen([sys.executable, str(engine.ROOT / "diagnostics.py"), command, *args, "--json"],
                                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        except (OSError, ValueError) as error:
            self.temp.cleanup()
            self.status.set(str(error))
            return
        self.status.set("Running " + command)
        self.progress.start()
        threading.Thread(target=self.collect, daemon=True).start()
        self.root.after(75, self.finish)

    def collect(self):
        try:
            out, err = self.child.communicate()
        except (OSError, ValueError) as error:
            try:
                if getattr(self, "operation", None) == "capture":
                    self.signal.touch()
                    self.child.wait(timeout=6)
                else:
                    self.child.kill()
                    self.child.wait(timeout=2)
            except (OSError, subprocess.TimeoutExpired) as cleanup:
                error = f"{error}. Check process {self.child.pid}: {cleanup}"
            self.inbox.put({"status": "error", "errors": [str(error)]})
            return
        try:
            result = json.loads(out)
            if not isinstance(result, dict) or not isinstance(result.get("status"), str):
                raise ValueError
            self.inbox.put(result)
        except ValueError:
            self.inbox.put({"status": "error", "errors": [err.decode(errors="replace") or "Cancelled"]})

    def finish(self):
        if self.inbox.empty():
            self.root.after(75, self.finish)
            return
        data = self.inbox.get()
        late = self.operation == "capture" and self.signal.exists() and data["status"] != "error"
        self.child = None
        self.temp.cleanup()
        self.progress.stop()
        if self.closing:
            self.root.destroy()
            return
        capture = self.report if self.operation == "analyze" else data
        notice = ""
        if capture.get("process_left_running"):
            notice = f"Process {capture['pid']} was running when recording ended. "
        self.status.set(notice + str(data.get("errors") or data.get("reason") or data["status"])[:180])
        if data["status"] == "error":
            self.evidence_rows = []
            self.display(self.details, data)
            self.tabs.select(2)
            return
        if self.operation == "discover":
            self.tools = [x for x in data["tools"] if x["status"] != "integrated"] + [
                x for x in self.tools if x["status"] == "output"]
        elif self.operation == "guide-section":
            self.evidence_rows = []
            self.display(self.details, data)
            self.tabs.select(2)
        elif self.operation == "readiness":
            self.evidence_rows = []
            self.display(self.details, data)
            self.tabs.select(2)
        elif self.operation == "guide":
            sections = list(dict.fromkeys(step[3] for flow in data["workflows"].values()
                                          for step in flow["steps"] if step[:3] == ["analyze", "INPUT", "--section"]
                                          and step[3] in engine.SECTIONS))
            self.step.configure(values=sections)
            if sections:
                self.step.current(0)
            data = {"investigations": [{"topic": topic, **{k: flow[k] for k in ("question", "check", "unavailable")}}
                                       for topic, flow in data["workflows"].items()],
                    "coverage_advice": data["coverage_advice"], "errors": data["errors"],
                    "status": data["status"], "errors_omitted": data["errors_omitted"],
                    "advice_omitted": data["advice_omitted"]}
            self.display(self.guide, data)
            self.tabs.select(5)
        elif self.operation == "summary":
            self.copy(data)
        elif self.operation == "timeline":
            webbrowser.open(Path(data["timeline"]).resolve().as_uri())
        else:
            self.evidence_rows = []
            self.report = data
            self.analyzed = self.source
            self.section.current(0)
            self.tools = [x for x in self.tools if x["status"] != "output"]
            for item in data.get("artifacts", []):
                for name, value in item.get("additional", {}).items():
                    self.tools.append({"name": name, "status": "output", "description": item["artifact"], "value": value})
            self.display(self.raw, data)
            self.display(self.details, data.get("artifacts", data))
            self.display(self.overview, engine.overview(data))
            self.tabs.select(0)
            if self.operation == "capture":
                self.path.set(self.destination)
                if late:
                    self.status.set("Stop arrived after recording ended. " + self.status.get())
                elif data["status"] == "complete":
                    self.automatic = True
                    try:
                        self.analyze()
                    finally:
                        self.automatic = False
                    if notice:
                        self.status.set(notice + self.status.get())
        self.populate()

    def cancel(self):
        if self.child:
            if self.operation == "capture":
                self.signal.touch()
            else:
                self.child.terminate()

    def close(self):
        if self.child:
            self.closing = True
            self.cancel()
        else:
            self.root.destroy()


def diagnostics_gui():
    try:
        root = tk.Tk()
    except tk.TclError as error:
        raise engine.DiagnosticError(4, str(error)) from error
    Window(root)
    root.mainloop()
