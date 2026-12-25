# MerlinOS OTA updates

The normal MerlinOS outputs are OTA-capable. `make all` refreshes
`merlinos.img` and `merlinos.iso`; the disk has a GRUB-readable FAT16 boot
partition with kernel slots A and B, a recovery kernel, and a separate MerlinFS
system partition. The build preserves the existing MerlinFS contents while
expanding its table from 64 to 128 paths.

The boot menu has one MerlinOS entry. When an update is staged, the boot
selector starts the separate recovery kernel automatically; recovery has no
framebuffer request and keeps the VGA text console. The recovery app draws an
ASCII progress bar with VGA colors: yellow title and fill, white status text,
blue version and track, and red error messages.

## Build and boot the OTA image

```sh
make all
make run
```

`make all-ota` and `make run-ota` remain aliases for the regular build/run
commands. In MerlinOS, run `sysupdate` from the shell. It downloads the manifest and package
from the configured `repo=` URL in `/etc/pget.conf`, validates the package
SHA-256, and stages the archive under `/system/ota`. Answer `y` to reboot into
the recovery updater immediately; any other key leaves the update for the next
reboot.

Recovery verifies the archive again, checks XZ CRC32 and each file digest,
backs up replaceable system files under `/system/ota/backup.pack`, writes the
new kernel to the inactive slot, and switches the active slot only after all
system files are installed. A failed file install restores the backup while
keeping the previous kernel selected. No updater state or package is stored
under `/tmp`.

## Build a package for PGet Pages

```sh
make ota-package OTA_VERSION=0.1.1 OTA_BUILD=145
```

This stages the built system apps, libraries, headers, linker support, and
certificate, then creates the package and manifest in
`build/pget-publish/ota/update/`. Copy that `update` directory into the PGet
repository at `ota/update/` and publish it. The resulting URLs must be:

```text
https://<your-pget-repository>/ota/update/manifest.ota
https://<your-pget-repository>/ota/update/merlin_ota_v0.1.1_build_145.xz
```

Override `OTA_RELEASE_DIR` if the publish folder should be somewhere else. The
compressed package is limited to 1 MiB because the current Merlin HTTP clients
download an update in one verified response. `ota-package` fails with the
compressed size if a release exceeds that limit.

The manifest contains the package SHA-256 and is fetched over HTTP or verified
HTTPS according to `/etc/pget.conf`. SHA-256 detects corruption and mismatched
downloads; it is not a signed release format.
