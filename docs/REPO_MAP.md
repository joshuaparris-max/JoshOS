# Compact repository map

`tools/repo_map.py` indexes C headers and sources under a root without building
or executing them. It records file paths, quoted includes, macros, structs and
likely function definitions with line numbers. It is a navigation aid, not a
compiler: the parser is comment-stripped and heuristic, and build directories
are excluded.

Commands:

```sh
python3 tools/repo_map.py --out /tmp/joshos-repo-map.json
python3 tools/repo_map.py --query pci_classify_storage
python3 tools/repo_map.py --self-test
```

`--query` prints only matching `path:line kind name` rows, so a task can locate
the relevant symbols without reading whole files or the whole JSON map. The map
is deterministic for the same tree; regenerate it instead of committing stale
JSON output.

At the time of writing the JoshOS scan indexed 110 C/H files, 599 functions and
77 structs, producing about 80 KB of JSON.
