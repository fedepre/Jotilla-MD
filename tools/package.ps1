$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
$stage = Join-Path $root 'build\portable'
New-Item -ItemType Directory -Path $stage -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $dist 'Jotilla-MD.exe') -Destination $stage
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination $stage
$readme = @'
Jotilla MD - Markdown Sticky Notes with Cloud Sync

An open-source (MIT) fork of GarauGarau/Jotilla by Alessio Garau.
Notes are stored as plain UTF-8 Markdown (.md) files with YAML frontmatter.

Run Jotilla-MD.exe. Ctrl+Alt++ creates a note at the mouse pointer.
Single-click the tray icon to recall the last used note; double-click for Note Explorer.
Right-click the tray icon for Note Explorer, New note, Sync & Folders, About Jotilla MD, and Exit.

Sync & Folders:
1. Choose your Cloud Drive Folder (Google Drive, OneDrive, or Dropbox) to sync notes across PC and Mac.
2. Untagged notes save in your Default Notes Folder (Jotilla-MD/Inbox).
3. Link any #tag to a folder in Tag Folders — folders inside your Cloud Drive sync everywhere.

Shortcuts:
Click "?" in any note's title bar to view all formatting, checklist, tag, and navigation shortcuts.
Use Ctrl+B/I/U, Ctrl+Shift+X, Ctrl+1/2/3/0, and Ctrl+L for Markdown formatting and checklists.
Keep portable.flag beside Jotilla-MD.exe to retain portable mode.

Original project: https://github.com/GarauGarau/Jotilla
'@
[IO.File]::WriteAllText((Join-Path $stage 'README.txt'), $readme, [Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText((Join-Path $stage 'portable.flag'), '')
$zip = Join-Path $dist 'Jotilla-MD-portable-x64.zip'
Compress-Archive -LiteralPath (Join-Path $stage 'Jotilla-MD.exe'),(Join-Path $stage 'README.txt'),(Join-Path $stage 'LICENSE'),(Join-Path $stage 'portable.flag') -DestinationPath $zip -Force
$assets = @('Jotilla-MD.exe','Jotilla-MD-Setup-x64.exe','Jotilla-MD-portable-x64.zip')
$lines = foreach ($name in $assets) {
    $hash = (Get-FileHash -LiteralPath (Join-Path $dist $name) -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $name"
}
[IO.File]::WriteAllLines((Join-Path $dist 'SHA256SUMS.txt'), $lines, [Text.UTF8Encoding]::new($false))
Get-Item -LiteralPath ($assets | ForEach-Object { Join-Path $dist $_ }) | Select-Object Name,Length
