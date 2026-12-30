<p align="center">
  <img src="docs/banner.png" alt="Bloodyfiles">
</p>

<p align="center">
  A file manager and a notepad for Windows, written in <a href="https://github.com/anomalyco/blood">Blood</a>.
</p>

<p align="center">
  <a href="https://github.com/zerb-ash/Bloody/releases/latest"><img src="https://img.shields.io/badge/Download-Windows_x64-a3101c?style=for-the-badge" alt="Download for Windows"></a>
</p>

## Install

1. Get `Bloodyfiles-0.1.0.zip` from [Releases](https://github.com/zerb-ash/Bloody/releases/latest).
2. Extract it.
3. Run `Install.cmd`.

You get Bloodyfiles and Bloodynotes in the Start menu. No admin rights needed. To remove them, go to Settings > Apps.

You can also run `bloodyfiles.exe` straight from the folder without installing.

> The programs are not code-signed. If Windows says "Windows protected your PC", click **More info**, then **Run anyway**.

Needs Windows 10 or 11, 64-bit.

<img src="docs/drip.png" alt="">

## Bloodyfiles

![Bloodyfiles](docs/files.png)

- Tabs, two panes (F3), list, grid, column and photo views
- Preview for pictures, video, audio and code. Space for full size
- Undo and redo for move, copy, rename and delete
- Bulk rename, duplicate finder, disk usage map, flatten folder
- Edit inside ZIP, 7z and tar. Open RAR and ISO
- Convert pictures, audio, video and documents
- Search every drive. Alt+Space for quick search
- Five themes, 46 languages

![Photos view](docs/photos.png)

## Bloodynotes

![Bloodynotes](docs/notes.png)

- Opens gigabyte text files right away
- Tabs, find and replace with regex, spell check, printing
- Syntax highlighting
- Headings, lists, bold, italic, links and tables

## Build

You need [Blood](https://github.com/anomalyco/blood) 0.0.26, Python with Pillow, and the Visual Studio C++ build tools.

```powershell
.\build.ps1
```

```powershell
.\release.ps1
```

For Windows on ARM, add `-Arch arm64` to either script. It needs the Visual Studio "MSVC ARM64 build tools" component.

The first builds both programs. The second also makes the zip in `dist\`.

### Automatic updates

Run `.\release.ps1 -NewKey` once and keep a copy of the key. Without it, installed copies cannot be updated. For each release, raise the version in `bloodyfiles\package.blood`, run `.\release.ps1`, and upload the zip, `manifest.txt` and `manifest.sig`.

## License

[MIT](LICENSE). Icons are [Hugeicons](bloodyfiles/LICENSE-HUGEICONS).
