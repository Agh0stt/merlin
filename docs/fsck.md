# MerlinFS integrity check and bitmap repair

Run `fsck` from the MerlinOS shell to inspect the MerlinFS volume. The
read-only scan covers:

- File-table entry types, sizes, extents, and stored entry counts.
- Canonical paths, duplicate paths, and missing parent directories.
- Cross-linked file extents and file extents whose bitmap bits are clear.
- Reserved metadata bitmap bits and allocated data sectors with no file entry.

The plain `fsck` command never repairs or writes filesystem contents. A volume
that needs the legacy mount-time bitmap migration is refused so the scan does
not write as a side effect.

The C SDK exposes the read-only report with `merlin_fsck_report` and
`merlin_fsck(report)`. A zero return means the scan completed; `report->issues`
is zero only when MerlinFS is clean. A negative return means the volume or disk
could not be scanned.

## Bitmap repair

`fsck --repair CONFIRM` performs a second integrity scan and repairs only
allocation bitmap inconsistencies. It refuses to proceed if there are invalid
table records, duplicate paths, missing parent directories, overlapping file
extents, or no room for a safe backup. Before changing the bitmap, it writes
the original bitmap sectors into a newly allocated, non-overlapping regular
file named `/home/fsck-bitmap-NN.bak`, marks that file in the table, and
persists the updated superblock. The bitmap is then rebuilt from valid file
extents plus the backup extent and scanned again. Existing files and their
contents are not rewritten.

The backup is the raw sequence of the original bitmap sectors. It is retained
as a normal file and is not automatically deleted. If final verification
fails, the command reports the backup path so it remains available for manual
recovery. Disk I/O failure during bitmap writes can leave a partial repair;
inspect the volume and retain the backup before retrying.

The C SDK exposes this operation as `merlin_fsck_repair()` with a
`merlin_fsck_repair_result`. It returns `0` after a verified repair, `1` when
the filesystem was already clean, `-2` when structural corruption makes
repair unsafe, `-3` when no backup path/table slot/contiguous safe extent is
available, `-6` when the rebuilt bitmap does not pass its verification scan,
and `-1` for memory or disk I/O failure. Once the backup has been published,
its number is returned in `backup_number` even if a later write or verification
step fails; the corresponding path is `/home/fsck-bitmap-NN.bak`.
