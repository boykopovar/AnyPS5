# Runtime call graph comparison

Compare two captures with `python tools/runtime_call_graph.py baseline.json --compare current.json`. The comparison
matches resolved consumers by module and offset and reports added and removed resolved providers by module and offset,
so image relocation does not count as a destination change. Unresolved edges and each capture's dropped-event count
are reported separately. Add `--json` for machine-readable output. Filters and `--limit` apply only to single-capture
reports.
