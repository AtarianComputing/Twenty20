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
- **Selectors** choose what is backed up: built-in ones, or your own rules by
  name, folder, size and date.
- **Compression** (optional, per set) and **Duplicate**, which keeps a copy of
  a folder up to date on another drive or a network drive.

> **Status:** in development. The GEM program backs up, restores, duplicates,
> verifies and looks after backup sets. It hasn't been tried on real hardware yet: keep
> your usual backups too.

## The GEM program: TWENTY20.APP

The main window has five tabs, each with its commands:

- **Backup:** *Backup...* opens the summary: the sources (drives and
  Subvolumes), the destination (a backup set), the selector, Normal or
  Recycle, and Verify. It remembers all of it, so a repeat backup is
  *Backup...*, *Backup*. While it works you see the file, the files and data
  done, the speed and the time, with *Pause* and *Stop*.

  *Restore...* offers three ways back:
  - *Whole Volume:* a drive or Subvolume made exactly as it was in a backup
    (what the backup didn't have is removed).
  - *Files from a Backup:* *Files Chosen...* shows what the backup held as a
    tree. Mark files and folders (a folder partly marked shows a dash), sort
    by name, size or date with the column titles, and *Find...* marks by
    name. Then replace the files that differ, copy in without replacing
    anything, or put everything into one folder.
  - *Find Files:* search every backup in a set by name (`let1` finds names
    with `let1` in them; `*` and `?` work too), mark what you want, and
    restore it, with or without the folders it was in.

  *Duplicate...* copies a folder (or a whole drive) to another folder, on
  another drive or a network drive, leaving the files that are already the
  same alone. With *Remove what isn't in the source* the copy becomes a
  mirror; a folder that holds a backup set is never touched.
- **Tools:** *Verify*, *Update Catalog*, *Rebuild Catalog*, and
  *Preferences...*: the look, compression for new sets, verifying, the size of
  the log.
- **Sets:** *Backup Sets...* (make, add existing, forget) and *Volumes...*
  (drives, and Subvolumes: folders backed up as if they were drives).
  A set lives in a folder (a drive, an NFS mount) or on an **FTP server**:
  give the server (`name` or `address`, `:port` if not 21), user, password
  and directory. Twenty20 makes the directory if it isn't there.
  *Compress the files* stores them packed (a fast LZ77 coder; ZIP, LZH, JPG,
  MP3 and other packed files are stored as they are).
- **Selectors:** the built-in selectors and your own. A selector of your own
  has rules to back a file up and rules to leave it out (these win). A rule
  looks at the file's name or the name of a folder it is in (is, contains,
  starts with, ends with, or a pattern with `*` and `?`), and can add a size
  (larger or smaller than so many KB) and a date (changed in the last, or not
  for, so many days). They are kept in `SELECT.CNF` next to the program.
- **Reports:** the *Backup Report* (every source in your sets, when it was
  last backed up and how many backups there are), *Set Contents* (the
  backups in a set) and the *Log*: everything Twenty20 has done, and any
  problems.

**Two looks:** `GoMiNT` (Platinum, as GoMiNT, with its fonts `JIBO09.FNT`
and `JINN08.FNT` next to the program or in `C:\GEMSYS`) or `Atari` (plain
AES buttons in the system font, so it looks like the rest of your desktop).
Choose on the Tools tab, or with `look =` in `TWENTY20.CNF`.

Twenty20 keeps its settings in `TWENTY20.CNF` and its log in `TWENTY20.LOG`,
next to the program. FTP passwords are kept in `TWENTY20.CNF` as typed, so
keep that file to yourself; the windows and the log never show them.

## Command line: T20CLI.TTP

```
t20cli newset SET --name NAME [--segment-mb N]   make a backup set in folder SET
              [--compress]                       (or ftp://user:password@host/dir)
t20cli backup SET SOURCE... [--selector NAME]    back up drives or folders into it
                            [--recycle] [--no-verify]
t20cli list SET [--files | --snapshot SOURCE]    what the set holds
t20cli snapshots SET                             every Snapshot, by session
t20cli restore SET SOURCE --to DIR               restore a Snapshot (below)
               [--session N] [--method M] [PATH...]
t20cli find SET PATTERN                          every stored version of a file
t20cli get SET ID... --to DIR [--folders]        restore versions found with find
t20cli verify SET                                read the whole set back and check it
t20cli update SET                                bring the catalog up to date
t20cli rebuild SET                               make a new catalog from the segments
t20cli duplicate SOURCE DEST [--selector NAME]   copy a folder, leaving what is the same
                 [--mirror] [--no-verify]        (--mirror: remove what isn't in SOURCE)
t20cli selectors                                 list the selectors
```

Put `--selectors FILE` first to use your own selectors from a `SELECT.CNF`,
e.g. `t20cli --selectors C:\TWENTY20\SELECT.CNF backup D:\SETS\MAIN C:\
--selector "Letters Only"`. In the file, each selector is a `selector = NAME`
line followed by `include =` and `exclude =` rules:
`file|folder PATTERN [top] [larger N] [smaller N] [newer DAYS] [older DAYS]`,
sizes in bytes or with `K` or `M`.

For example: `t20cli newset D:\BACKUP\MAIN --name Main`, then
`t20cli backup D:\BACKUP\MAIN C:\` as often as you like.

- **Selectors:** `all` (the default), `notemp` (no `*.TMP`, `*.BAK`, `TMP`,
  `TEMP` or `CACHE` folders), `documents` (no programs or system folders),
  `programs` and `system` (`AUTO`, `MINT`, `GEMSYS`, `CPX` and the settings
  files at the top of the drive), and your own.
- **Compression** is set when the set is made (`--compress`) and applies to
  every backup into it. Files up to 2 MB are packed; larger ones, and files
  that don't get smaller, are stored as they are.
- **Recycle** empties the set and starts it again.
- **Restore** takes the latest Snapshot of a source, or the one from
  `--session N` (see `t20cli snapshots`), and one of four methods:
  - `retrieve` (the default): copies the files and folders into `DIR`. It
    never replaces anything: a name already in use gets a `~1` name.
  - `files`: copies just the files, all into `DIR`.
  - `replace`: puts the files back where they were in `DIR`, replacing the
    ones that differ. Files the Snapshot doesn't have are left alone.
  - `volume` (needs `--yes`): makes `DIR` exactly as the Snapshot was, which
    also removes everything the Snapshot doesn't have. The set you restore
    from, and any other backup set in `DIR`, are left alone.

  Give paths (relative to the source, `*` and `?` allowed) to restore only
  those, e.g. `t20cli restore D:\BACKUP\MAIN C:\ --to C:\ --method replace
  DOCS\LETTER.TXT`. Every file is written under a temporary name and checked
  first, so a damaged copy in the set never replaces the file you have.
- **Find** searches every backup: a pattern with a `/` matches the whole
  path, otherwise just the name. `get` restores the versions it lists, by
  their number.
- **Rebuild** makes a new catalog from the segments, if `CATALOG.CAT` and
  `CATALOG.BAK` are both lost or damaged.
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
make testapp      # build/t20test.app: the GEM program with test scripts
```

`wsl-build.sh` does the same in WSL: `wsl-build.sh` for the Atari builds,
`wsl-build.sh test` for the tests. `tests/aranym-cli.sh` runs `T20CLI.TTP`
inside ARAnyM (FreeMiNT with memory protection) on the atari-workbench setup;
`tests/aranym-gui.sh` plays `tests/gui-test.txt` (or `gui-m6.txt`: selectors,
compression, reports, Duplicate) in the GEM program there and takes
screenshots. `tests/ftp.sh` (part of `make test`) checks FTP sets
against `tests/ftpd.py`, a small FTP server in Python; `tests/aranym-ftp.sh`
runs the GEM program against it in ARAnyM, on a network of their own.

## Licence

Twenty20 is free software under the GNU General Public License, version 3 or
later. See [LICENSE](LICENSE).
