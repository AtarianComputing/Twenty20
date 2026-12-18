# Twenty20

*Because hindsight is 20/20.*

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

> **Status:** in development. The backup engine works from the command line
> (`T20CLI.TTP`, below); restoring and the GEM program come next. Don't rely on
> it for real backups yet: until restore exists, a set can't be read back.

## Command line: T20CLI.TTP

```
t20cli newset SET --name NAME [--segment-mb N]   make a backup set in folder SET
t20cli backup SET SOURCE... [--selector NAME]    back up drives or folders into it
                            [--recycle] [--no-verify]
t20cli list SET [--files | --snapshot SOURCE]    what the set holds
t20cli verify SET                                read the whole set back and check it
t20cli update SET                                bring the catalog up to date
t20cli selectors                                 list the selectors
```

For example: `t20cli newset D:\BACKUP\MAIN --name Main`, then
`t20cli backup D:\BACKUP\MAIN C:\` as often as you like.

- **Selectors:** `all` (the default), `notemp` (no `*.TMP`, `*.BAK`, `TMP`,
  `TEMP` or `CACHE` folders), `documents` (no programs or system folders),
  `programs` and `system` (`AUTO`, `MINT`, `GEMSYS`, `CPX` and the settings
  files at the top of the drive).
- **Recycle** empties the set and starts it again.
- **Verify** is on by default: after a backup, everything it wrote is read
  back and checked.
- **The set is a folder** of files with 8.3 names: `SET.INF`, the catalog
  `CATALOG.CAT` (and the previous one, `CATALOG.BAK`) and the data in
  segments, `S0000001.SEG` and on. Segments are only ever added to, never
  changed. If a backup is stopped or the machine crashes, the next backup
  renames the unfinished segment to `.CUT` and goes on; the set is as it was
  before.

Exit codes: 0 done; 1 done with errors (see the messages); 2 wrong
arguments; 3 the catalog is out of date (run `t20cli update`); 4 stopped.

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
`wsl-build.sh test` for the tests. `tests/aranym-cli.sh` runs `T20CLI.TTP`
inside ARAnyM (FreeMiNT with memory protection) on the atari-workbench setup.

## Licence

Twenty20 is free software under the GNU General Public License, version 3 or
later. See [LICENSE](LICENSE).
