# Pakman repository format

Pakman keeps its repository URL in `/etc/pakman.conf`, its downloaded index in
`/home/pakman.db`, and Pakman-managed installed package records in
`/etc/installed.cfg`. The latter records the package version, installer file,
SHA-256 digest, and the package's explicitly owned file paths.

Configure a plain HTTP repository, then refresh its index:

```text
pakman repo http://packages.example.test/merlin
pakman update
pakman search hello
pakman install hello
pakman upgrade
pakman list
pakman uninstall hello
```

Serve `index.pak` at the configured base URL and put each `.xins` installer in
the same directory. The index is UTF-8/ASCII text with one record per line:

```text
MERLIN-PAK/1
hello|1.2.0|hello-1.2.0.xins|<64 lowercase SHA-256 hex digits>|/bin/hello.xf,/lib/libhello.dl
```

Fields are package name, dotted numeric version, basename of a `.xins` file,
SHA-256 of the exact installer bytes, and a comma-separated list of package
owned regular files. Pakman limits paths to the current MerlinFS path limit and
rejects traversal and paths reserved for its own configuration. Every owned
file should be listed. Uninstall removes those files only when no other
installed package claims them; it does not run installer code to uninstall.

Generate the digest on the repository host with `sha256sum hello-1.2.0.xins`
and put the first field's 64 hex digits in the index. Upload `index.pak` and
the named `.xins` files to that same repository directory.

Pakman verifies the complete `.xins` SHA-256 before writing or executing it, and
only records a package after the installer exits successfully. This currently
uses plain HTTP. A hash from an unauthenticated HTTP index detects accidental
corruption but does not authenticate the publisher; use only a repository you
trust until HTTPS or signed indexes are added. Package installers are executable
programs and should be reviewed before publishing.

The current HTTP implementation supports bounded HTTP GET over IPv4/TCP,
including DNS lookup, `Content-Length`, and chunked response bodies. TLS,
redirect following, IPv6, dependency solving, and package signatures are not
implemented yet.
