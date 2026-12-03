# Universal catalog v3

Personal authorized files only. Categories: Switch 2, Switch 1, updates, homebrew, archives, folders, other. No extension allowlist, including NUP and extensionless files. Platform is explicit catalog metadata, not inferred from extension. Downloads never install or execute files.

Destination: sdmc:/switchrom/. Optional platform subdirectories Switch2, Switch1, Other. Multi-selection and queue. Folder entries use an explicit server manifest of relative paths and URLs; preserve hierarchy, reject absolute paths, traversal, invalid filesystem names, and collisions. Empty directories can be represented separately. Each file uses a temporary .part path and is finalized only after successful transfer. Optional size and SHA-256 verification. UI filters by category and platform; show file count, size, free space and download progress.

Status: specification, not yet implemented in the NRO. Existing prototype supports single-file downloads and a flat TSV catalog.
