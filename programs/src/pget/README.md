# PGet repository format

PGet keeps its repository URL in `/etc/pget.conf`, its downloaded index in
`/home/pget.db`, and PGet-managed installed package records in
`/etc/installed.cfg`. The latter records the package version, installer file,
SHA-256 digest, and the package's explicitly owned file paths.

Configure an HTTP or HTTPS repository, then refresh its index:

```text
pget repo http://packages.example.test/merlin
pget update
pget search hello
pget install hello
pget upgrade
pget list
pget uninstall hello
```

Serve `index.pak` at the configured base URL and put each `.xins` installer in
the same directory. The index is UTF-8/ASCII text with one record per line:

```text
MERLIN-PAK/1
hello|1.2.0|hello-1.2.0.xins|<64 lowercase SHA-256 hex digits>|/bin/hello.xf,/lib/libhello.dl
```

Fields are package name, dotted numeric version, basename of a `.xins` file,
SHA-256 of the exact installer bytes, and a comma-separated list of package
owned regular files. PGet limits paths to the current MerlinFS path limit and
rejects traversal and paths reserved for its own configuration. Every owned
file should be listed. Uninstall removes those files only when no other
installed package claims them; it does not run installer code to uninstall.

Generate the digest on the repository host with `sha256sum hello-1.2.0.xins`
and put the first field's 64 hex digits in the index. Upload `index.pak` and
the named `.xins` files to that same repository directory.

PGet verifies the complete `.xins` SHA-256 before writing or executing it, and
only records a package after the installer exits successfully. HTTPS validates
the server certificate and hostname with the bundled CA roots. HTTP remains
available for local repositories but does not authenticate the publisher.
Package installers are executable programs and should be reviewed before
publishing.

PGet supports bounded HTTP GET over IPv4/TCP, including DNS lookup,
`Content-Length`, and chunked response bodies. HTTPS uses TLS 1.2 through Mbed
TLS. Redirect following, IPv6, dependency solving, and signed repository
indexes are not implemented yet.
