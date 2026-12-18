# Twenty20

*Back up, because hindsight is 20/20.*

Twenty20 is a backup program for FreeMiNT (MagiC support is being worked
on). Every backup goes into a
**backup set** that keeps every version of your files, so you can look back
and restore a single file, or a whole drive, as it was on any day you backed
it up.

> **Twenty20 is new and needs testing.** It has been tested in ARAnyM and on
> a Raven 68060 under FreeMiNT (including backups over FTP to a NAS), but not
> yet by many people on many setups. Please don't
> trust it as your only backup yet: keep your usual backups as well, check
> that you can restore from a Twenty20 set before you rely on it, and report
> what you find. Testing by the community is what will make it trustworthy.
>
> **MagiC:** version 0.9 is for FreeMiNT. Under MagiC, FTP backup sets don't
> work yet (MagiCNet refuses a socket call Twenty20 makes); MagiC compatibility
> is being worked on for the next version.

- **Incremental:** after the first backup, only new and changed files are
  copied. A file that is already in the set is never stored twice.
- **Snapshots:** each backup records every file and folder on the drive, so
  a drive can be restored exactly as it was.
- **Backup sets** on a local drive, an NFS share or an FTP server, optionally
  compressed.
- **Restore** a whole drive, files from any backup, or search every backup
  for all versions of a file.
- **Selectors** choose what is backed up: built-in ones, or your own rules by
  name, folder, size and date.
- **Duplicate** keeps a copy of a folder up to date on another drive or a
  network drive.
- **Two looks:** Platinum, as [GoMiNT](https://github.com/AtarianComputing/GoMiNT),
  or the plain Atari look of your AES.

![Twenty20's main window](docs/img/main.png)

- [Why Twenty20](#why-twenty20)
- [Installation](#installation)
- [A first backup](#a-first-backup)
- [Restoring](#restoring)
- [Backup sets](#backup-sets): folders, NFS and FTP, compression
- [Selectors](#selectors), [Duplicate](#duplicate), [Reports](#reports),
  [Tools and Preferences](#tools-and-preferences)
- [Files](#files), [Command line](#command-line-t20clittp)
- [Requirements](#requirements), [Known limitations](#known-limitations)
- [Building and testing](#building-and-testing), [Releases](#releases),
  [Licence](#licence)

## Why Twenty20

I've used Retrospect on 68K Macs for years, and I still do. It does one job and does it well: every backup goes into a backup set
that remembers every version of every file, the next backup copies only
what has changed, and getting a file back means picking a date and a name
instead of digging through old copies. When something goes wrong, the
backup is simply there.

The Atari never had anything like it. There are tools that copy folders and
tools that make disk images, but nothing that keeps a history you can look
back through, restores a whole drive as it was on a given day, or searches
every backup for every version of one file.

Twenty20 brings that way of working to FreeMiNT and MagiC. The idea was to
build on what had proven itself, not to clone a program:

- **Proven concepts:** backup sets with a catalog; incremental backups that
  never store the same file twice; a Snapshot of each drive at each backup;
  restoring a whole drive, the files you mark, or whatever a search finds;
  selectors with include and exclude rules; Recycle, Verify, and rebuilding
  the catalog from the set.
- **Proven conventions:** a summary window that shows the sources, the
  destination and the selector before anything starts; a progress window with
  Pause and Stop; a file browser with triangles and check marks; a log, and a
  report of how long ago each drive was backed up.
- **No reverse engineering, no copying:** Twenty20 shares no code, file
  formats, names, artwork or text with Retrospect, and it can't read
  Retrospect's backup sets. Its own format is made for the Atari: a set's
  own files have 8.3 names, so a set works on any drive; its segments are
  only ever added to, so a crash can't spoil what is already there; and sets
  can be on a local drive, an NFS share or an FTP server. Your files keep
  their long names.
- **Not every feature:** what a single Atari doesn't need is left out: tape
  drives and autoloaders, backup servers and network clients, scripting. What
  is left is a light program that does the everyday part well.

Retrospect is a trademark of its owner. Twenty20 is an independent program,
not affiliated with or endorsed by them.

## Installation

1. Unpack the release zip and copy its `TWENTY20` folder anywhere, for
   example `C:\TWENTY20`. It holds `TWENTY20.APP`, its icons
   (`TWENTY20.RSC`), the command-line tool `T20CLI.TTP` and the two fonts of
   the Platinum look.
2. Start `TWENTY20.APP`. It keeps its settings (`TWENTY20.CNF`), your own
   selectors (`SELECT.CNF`) and its log (`TWENTY20.LOG`) in its own folder,
   so keep that folder somewhere it can write.

## A first backup

1. On the **Sets** tab, click *Backup Sets...*, then *New Set...*. Give the
   set a name, and choose a folder for it on another drive than the ones you
   back up (or an FTP server: see [Backup sets](#backup-sets)). *Make*.
2. On the **Backup** tab, click *Backup...*. This is the summary:

   ![The backup summary](docs/img/backup.png)

   - *Sources...*: tick the drives to back up. *Volumes...* on the Sets tab
     adds **Subvolumes**: folders backed up as if they were drives.
   - *Destination...*: the backup set.
   - *Selecting*: which files (see [Selectors](#selectors)).
   - *Normal* copies only what is new or changed; *Recycle* empties the set
     first and copies everything.
   - *Verify after the backup* reads back everything the backup wrote.
3. *Backup*. You see the file at hand, the files and data done, the speed and
   the time, with *Pause* and *Stop*:

   ![A backup that has finished](docs/img/backup-done.png)

Twenty20 remembers the summary, so the next backup is *Backup...*, *Backup*,
and it copies only what has changed since. Stopping a backup, or a crash
during one, leaves the set as it was before.

## Restoring

*Restore...* on the Backup tab asks for a set, then offers three ways back:

- **Whole Volume:** a drive or Subvolume made exactly as it was in a backup
  you choose. Files the backup didn't have are removed (the set itself, and
  any other backup set on that drive, are left alone).
- **Files from a Backup:** *Files Chosen...* shows what the backup held as a
  tree. Mark files and folders (a folder partly marked shows a dash), sort by
  name, size or date with the column titles, and *Find...* marks by name.

  ![Choosing files to restore](docs/img/browser.png)

  Then choose how: *Replace* the files that differ, *Retrieve* them into a
  folder without replacing anything (a name in use gets a `~1` name), or put
  them all into one folder.
- **Find Files:** search every backup in a set by name (`let1` finds names
  with `let1` in them; `*` and `?` work too), mark the versions you want, and
  restore them, with or without the folders they were in.

Every file is written under a temporary name and checked first, so a damaged
copy in the set never replaces the file you have.

## Backup sets

*Backup Sets...* on the Sets tab makes new sets, adds sets you already have
(*Add Existing...*, for example after reinstalling) and forgets the ones you
no longer use (the files stay where they are).

- **A folder:** on any drive, including a network drive mounted with NFS.
- **An FTP server:** give the server (a name or address, `:port` if not 21),
  user, password and directory. Twenty20 makes the directory if it isn't
  there. Restores fetch only the parts of the set they need.

  ![A backup set on an FTP server](docs/img/ftp-set.png)

  The password is kept in `TWENTY20.CNF` as you typed it, so keep that file
  to yourself. The windows and the log never show it.

  Downloads use a small TCP receive window (4 KB), so a fast server sends
  only a few packets at a time. Some Atari network cards lose packets in
  longer bursts: on a Raven 68060, downloads from a NAS ran at 40 KB/s with
  the usual window and at over 220 KB/s with 4 KB. To use another size, set
  the environment variable `T20_FTP_WINDOW` to the size in KB (`0` for the
  system's default).
- **Compress the files:** chosen when the set is made, and used for every
  backup into it. Sets take less room and backups take a little longer. Files
  up to 2 MB are packed; larger files, files that don't get smaller, and
  packed formats (ZIP, LZH, ARC, GIF, JPG, PNG, MP3 and so on) are stored as
  they are.

A set is a folder of files with 8.3 names, so it can go on any drive, even
one without long file names: `SET.INF`, the catalog
`CATALOG.CAT` (and the one before it, `CATALOG.BAK`) and the data in segments
`S0000001.SEG` and on. Segments are only ever added to. Don't change the
files in a set; copying the whole folder elsewhere is fine.

## Selectors

A selector chooses what a backup or a Duplicate copies. The built-in ones:

| Selector | Chooses |
|----------|---------|
| All Files | everything |
| All Except Temporary | no `*.TMP`, `*.BAK`, `*.$$$`, and no `TMP`, `TEMP` or `CACHE` folders |
| Documents | no programs, and no system folders |
| Programs | `PRG`, `APP`, `TOS`, `TTP`, `GTP`, `ACC` and the like |
| System | `AUTO`, `MINT`, `GEMSYS`, `CPX` and `MAGIC`, and the settings files at the top of the drive |

On the **Selectors** tab, *New...* makes your own. It has rules to back a file
up, and rules to leave it out, which win:

![Editing a selector](docs/img/selector.png)

A rule looks at the file's name, or the name of a folder it is in. The name
*is*, *contains*, *starts with* or *ends with* some text, or *matches* a
pattern with `*` and `?`. A rule can also look only at the top of the source,
and add a size (larger or smaller than so many KB) and a date (changed in the
last so many days, or not changed for so many days). Upper and lower case
are the same.

Your selectors are kept in `SELECT.CNF`, one block each:

```
selector = Letters Only
include = file let* smaller 10K
exclude = folder games
```

A rule there is `file|folder PATTERN [top] [larger N] [smaller N] [newer DAYS]
[older DAYS]`, with sizes in bytes or with `K` or `M`, and a pattern with
spaces in `"quotes"`.

## Duplicate

*Duplicate...* on the Backup tab copies a folder (or a whole drive) to
another folder: on another drive, or a network drive. Files that are already
the same (size and date) are left alone, so the next Duplicate copies only
what changed. Dates and attributes are kept.

![Duplicate](docs/img/duplicate.png)

*Remove what isn't in the source* makes the copy a mirror: files and folders
the source doesn't have are deleted. Twenty20 asks before it starts, and never
touches a folder that holds a backup set. A Duplicate is a plain copy, not a
backup set: it has one version of each file.

## Reports

- **Backup Report:** every source in your backup sets, when it was last
  backed up, how long ago that was, and how many backups of it there are.

  ![The Backup Report](docs/img/report.png)
- **Set Contents:** the backups in a set: when, how many files, how much was
  stored, and from which sources.
- **Log:** everything Twenty20 has done, and any problems it found. The log
  keeps its newest lines up to a size you set in Preferences.

## Tools and Preferences

- **Verify** reads a whole set back and checks every copy in it.
- **Update Catalog** adds backups the catalog is missing, after the program
  or the computer stopped during a backup.
- **Rebuild Catalog** makes a new catalog from the set itself, if the catalog
  is lost or damaged. Every copy in a set carries its full path, so this
  always works.
- **Preferences:** the look, compression for new sets, verifying after every
  backup, and the size of the log.

**The two looks:** *GoMiNT* (Platinum, as GoMiNT, in the fonts `JIBO09.FNT`
and `JINN08.FNT` next to the program or in `C:\GEMSYS`; without them, the
system font) or *Atari* (the AES's own buttons in the system font, so it looks
like the rest of your desktop).

![The Atari look](docs/img/atari-look.png)

## Files

Twenty20 keeps these in its own folder:

| File | What it holds |
|------|---------------|
| `TWENTY20.CNF` | Settings: the look, fonts, your backup sets and Subvolumes, the last backup and Duplicate. Text, one `name = value` a line. |
| `SELECT.CNF` | Your own selectors (see [Selectors](#selectors)). |
| `TWENTY20.LOG` | The log. |

`TWENTY20.RSC` holds Twenty20's icon, a pair of glasses, for your desktop's
icon collection: 16x16 (object 1) and 32x32 (object 2), each in 256 and 16
colours and mono. The program doesn't need it. GoMiNT's own icon set has the
16x16 one too, for its task bar.

## Command line: T20CLI.TTP

`T20CLI.TTP` does everything the program does, from a shell or a script.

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

For example: `t20cli newset D:\BACKUP\MAIN --name Main`, then
`t20cli backup D:\BACKUP\MAIN C:\` as often as you like.

- **SET** is the folder that holds a set, or `ftp://user:password@host/dir`
  (`%40` for an `@` in the password).
- **Selectors:** `all` (the default), `notemp`, `documents`, `programs`,
  `system`, or the name of one of your own. Put `--selectors FILE` first to
  read your own: `t20cli --selectors C:\TWENTY20\SELECT.CNF backup
  D:\BACKUP\MAIN C:\ --selector "Letters Only"`.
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
  DOCS\LETTER.TXT`.
- **Find** searches every backup: a pattern with a `/` matches the whole
  path, otherwise just the name. `get` restores the versions it lists, by
  their number.

Exit codes: 0 done; 1 done with errors (see the messages); 2 wrong
arguments; 3 the catalog is out of date (run `t20cli update`); 4 stopped.

## Requirements

- FreeMiNT with XaAES. (MagiC: being worked on, see below.)
- A 68020-68060 CPU (TT, Falcon, Raven, ARAnyM).
- 256 colours.
- For FTP sets: a network (MiNT-Net under FreeMiNT, MagiCNet under MagiC).

Long file names are backed up and restored as they are, wherever the file
system has them: VFAT drives under FreeMiNT and MagiC, ext2, NFS. Restore
long names onto a drive that has them.

## Known limitations

- **Needs testing by the community.** Twenty20 has been tested in ARAnyM
  under FreeMiNT and on a Raven 68060 under FreeMiNT, not yet on a wide
  range of machines, drives and servers. Don't use it as your only backup yet: keep
  your usual backups too, and try a restore before you depend on a set.
  Reports of what works and what doesn't are very welcome.
- **MagiC is not supported yet.** FTP sets fail under MagiCNet ("the
  server didn't greet: Permission denied"), and it hasn't been tested
  further there. MagiC compatibility is being worked on.
- FTP passwords are kept in `TWENTY20.CNF` as typed.
- Backups are started by hand: there is no scheduler.
- The Backup Report shows when each source was backed up, not how many
  files a backup couldn't read: that is in the log.
- Duplicate copies between folders; it doesn't copy to FTP servers.

## Building and testing

With the m68k-atari-mintelf GCC 13 toolchain:

```
make              # build/twenty20.app and build/t20cli.ttp
make test         # t20cli for the build machine, then the tests
make testapp      # build/t20test.app: the GEM program with test scripts
```

`wsl-build.sh` does the same in WSL: `wsl-build.sh` for the Atari builds,
`wsl-build.sh test` for the tests, and `wsl-build.sh release` for the release
zip (below).

`art/` holds the icon's pictures (`twenty20-16.png`, `twenty20-32.png`, in
colours of the NVDI palette); `python3 art/mkrsc.py` makes `TWENTY20.RSC`
and `src/glasses.h` (the glasses the program draws) from them.

- `tests/run.sh` and `tests/ftp.sh` (both part of `make test`) check the
  engine through `t20cli`: backups, every restore method, crashes, damaged
  sets, selectors, compression and Duplicate. `tests/ftp.sh` runs the same
  commands on an FTP set, against `tests/ftpd.py`, a small FTP server in
  Python.
- `tests/aranym-cli.sh` runs `T20CLI.TTP` inside ARAnyM (FreeMiNT with memory
  protection) on the atari-workbench setup.
- `tests/aranym-gui.sh` plays a script in the GEM program there and takes
  screenshots: `tests/gui-test.txt` (backups and restores) or
  `tests/gui-m6.txt` (selectors, compression, reports, Duplicate).
  `tests/aranym-ftp.sh` runs the GEM program against the FTP server, on a
  network of their own.

## Releases

Builds are published as GitHub releases of this repository. Set
`T20_VERSION` in `src/version.h`, run `wsl-build.sh release` (it makes
`dist/twenty20-VERSION.zip`), tag the version (`git tag vVERSION && git push
origin vVERSION`) and attach the zip: `gh release create vVERSION
dist/twenty20-VERSION.zip`. `dist/` is not part of the tree.

## Licence

Twenty20 is free software under the GNU General Public License, version 3 or
later. See [LICENSE](LICENSE). Its window drawing comes from GoMiNT, under the
same licence.

The licence covers Twenty20's own work. The release zip also holds
`JIBO09.FNT` and `JINN08.FNT`, GEM fonts from the jinnee desktop, which keep
their own terms.

Twenty20 follows the ideas of Retrospect for the classic Mac (see
[Why Twenty20](#why-twenty20)) but shares no code, files or file formats
with it.
