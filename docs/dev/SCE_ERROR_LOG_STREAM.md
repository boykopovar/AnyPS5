# SCE error log stream

Pipe a log through `python tools/sce_error.py --log-stream --json`. The tool finds standalone hexadecimal SCE error
tokens, groups equal values, and reports occurrence counts, first input line and matching repository definitions. It
does not include input log text in its output. Use `--library` or `--facility` to filter definitions. The mode cannot
be combined with positional queries, `--facilities` or `--conflicts`.
