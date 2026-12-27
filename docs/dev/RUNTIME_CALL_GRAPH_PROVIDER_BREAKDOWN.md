# Runtime call graph provider breakdown

Run `python tools/runtime_call_graph.py call-graph.json --provider-breakdown` to group observed calls by guest
library and import name, then by resolved provider module and offset. Each group reports total calls and distinct
consumer sites. `--limit` applies after groups are formed. `--consumer`, `--provider`, `--library` and `--unresolved`
filter the observed edges before grouping. Unresolved providers retain their raw address and appear as separate groups.
Add `--json` for machine-readable output; capture-wide `total_calls` and `dropped_callsite_events` remain available.
