# MerlinFS capacity reporting

The ring-3 shell's `df` command uses the additive `SYS_FS_STATFS` syscall (58)
to report data capacity and file-table capacity from the mounted MerlinFS
superblock and entries. Existing syscall 35 (`SYS_FS_STATS`) keeps its original
three-word ABI.

The C SDK exposes the same snapshot through `merlin_fs_statfs()` and
`merlin_fs_statfs_info` in `programs/merlin.h`. A successful call returns zero;
invalid pointers, allocation failure, disk I/O errors, or inconsistent
filesystem metadata return a negative value. The snapshot has 13 32-bit words
in this order:

1. Total filesystem sectors.
2. Data sectors total, used, and free.
3. File-table entries total, used, and free.
4. Regular file count and directory count.
5. Sector size in bytes.
6. Reserved sectors, data start sector, and bitmap sector count.

MerlinFS sectors are 512 bytes. `df` displays data capacity in KiB, including
half-KiB values for odd sector counts, then prints the live entry counts. The
reported table count includes both files and directories.
