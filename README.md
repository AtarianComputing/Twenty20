# Twenty20

*Backups with 20/20 hindsight.*

Twenty20 is a backup program for FreeMiNT and MagiC. Every backup goes into a
**backup set** that keeps every version of your files, so you can look back
and restore a single file, or a whole drive, as it was on any day you backed
it up.

- **Incremental:** after the first backup, only new and changed files are
  copied. A file that is already in the set is never stored twice.
- **Snapshots:** each backup records every file and folder on the drive, so
  a drive can be restored exactly as it was.
- **Backup sets** on a local drive, an NFS share or an FTP server.
- **Restore** a whole drive, files from any backup, or search every backup
  for all versions of a file.

> **Status:** in development. This build only shows the version.

## Requirements

- FreeMiNT with XaAES, or MagiC.
- A 68020-68060 CPU (TT, Falcon, Raven, ARAnyM).
- 256 colours.

## Building

With the m68k-atari-mintelf GCC 13 toolchain:

```
make              # build/twenty20.app and build/t20cli.ttp
make test         # t20cli for the build machine, then the tests
```

`wsl-build.sh` does the same in WSL: `wsl-build.sh` for the Atari builds,
`wsl-build.sh test` for the tests.

## Licence

Twenty20 is free software under the GNU General Public License, version 3 or
later. See [LICENSE](LICENSE).
