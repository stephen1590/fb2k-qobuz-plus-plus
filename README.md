# foo_qobuz — Qobuz Streaming Plugin for foobar2000 (Windows)

Streams music from [Qobuz](https://www.qobuz.com/) directly inside foobar2000 on Windows with rich metadata, album art viewing, and hi-res audio support.

> [!IMPORTANT]
> **Platform Support**: This is a **Windows** plugin (Windows 10 / 11, 32-bit and 64-bit). yasudaz's fork was Windows only. This one can also be built on Linux, and runs there through Wine. **macOS is NOT supported**.

![Qobuz Search as a tab in Columns UI, and the Qobuz actions in the right-click menu](screenshots/updateQobuzLibrary.png)

---

## New in this fork

- **Qobuz Hearted and 'Local' library**:
  - **Add Album to Library** saves an album as small `.qobuz` files, one per track. **They hold details as JSON only, never a local audio file. All playbacks are streamed.**
  - Albums show up in Album List and other library viewers. Playback streams from Qobuz.
  - Hearted albums, artists and songs can sync from your Qobuz account.
  - Files play only with this plugin and an active subscription.
- **Hearts**:
  - Right-click an album or track to heart it, its album or its artist on Qobuz.
- **Search panel**:
  - Add **Qobuz Search** to your layout, for example as a tab. It works in the default interface and in Columns UI. The popup under **View → Qobuz → Search…** still works.
  - Both use standard controls and follow your system colours, and the font and dark mode of foobar2000. Fields wrap to fit narrow panels.
- **Better search**:
  - Search by keywords, artist, title or label. One field alone searches only that field on Qobuz.
  - **Narrow results** filters the loaded results by text, genre, label, year range and quality. It replaces the Hi-Res checkbox.
  - Right-click a column header to choose columns, including genre, label, composer, ISRC and UPC. Columns scale with the window.
  - Loads up to 1,000 results, the most Qobuz returns per search.
- **Track list in Album Properties**:
  - Shows every track of the album. Double-click plays one, and right-click offers the same actions as in search.
- **Withdrawn tracks**:
  - Tracks that Qobuz withdrew are marked as unavailable instead of playing a 30-second sample.
- **Broken tracks**:
  - A track that Qobuz refuses is skipped, and Qobuz is not asked for it again for 5 minutes. With Repeat on, playback stops when nothing else is left to play.
- **Kept covers**:
  - The cover of a saved album is stored in its folder as a `qobuz-cover-….jpg` file, so it is downloaded once. It goes when no saved track is left in that folder.
- **Play reports**:
  - Tell Qobuz what you play and for how long, so artists can be credited. Off until you turn it on.
- **Building on Linux works again**:
  - The original author's setup stopped working in yasudaz's fork.
- **Tests**:
  - A new "feature", added to account for the library integration. They were vibecoded. See [Tests](#tests).

---

## Already in yasudaz's fork

These come from [yasudaz/fb2k-qobuz-plus](https://github.com/yasudaz/fb2k-qobuz-plus) 0.1.4, which this fork builds on.

- **Album Properties Dialog (`Album Properties...`)**:
  - Inspect comprehensive album metadata (Title, Artist, Composer, Label, Genre, Release Date, UPC, Audio Specs, Volume, Copyright).
  - Top-aligned square album art display that resizes proportionally with the window.
  - Dedicated "Show Album Art" launcher button.
  - Scrollable Credits & Performers list.
  - Rich HTML rendering for album Description & Editorial Reviews (with clean plain-text fallback).
  - One-click "Add to Playlist" (adds all album tracks) and "Open in Web" buttons.

  ![Album Properties window with cover, details, credits and review](screenshots/qobuzAlbumProperties.png)

- **Track Properties Dialog (`Track Properties...`)**:
  - Inspect full track metadata (Title, Artist, Composer, Work, Album, Label, Genre, Release Date, UPC, Audio Specs, Track/Disc numbers, ISRC, ReplayGain track gain & peak, Copyright, Performers & Credits).
  - Dedicated buttons to add to playlist, show album art, and open in web.
- **Standalone Album Art Viewer (`Show Album Art`)**:
  - View full-resolution cover art in a clean, resizable standalone window from context menus or property dialogs.
- **Enhanced Search Dialog (`View → Qobuz → Search…`)**:
  - **Album Search by default** with a single-click switch to Track Search.
  - Clickable column headers with interactive sorting (Title, Artist, Album/Tracks, Year/Date, Hi-Res, Quality).
  - Configurable maximum search results in Preferences.
  - Pressing "Enter" in the search box immediately executes the search.
  - Fixed metadata preservation so track numbers, disc numbers, and titles appear immediately in playlists.
- **Per-Monitor High-DPI & Multi-Monitor Support**:
  - Dynamic dialog unit (`MapDialogRect`) calculations instead of hardcoded pixel sizes.
  - Flawless rendering on **4K high-DPI displays** (150%, 175%, 200% scaling) without squished text or overlapping controls.
  - Seamless layout re-adaptation when moving between 4K displays and Full HD (100% DPI) displays (`WM_DPICHANGED`).

---

## Features

- **Search Albums & Tracks** by keyword via **View → Qobuz → Search…**
- **Album & Track Properties** via right-click context menu or dialog buttons.
- **Standalone Cover Art Viewer** for detailed artwork inspection.
- **Playlist Integration** — add individual tracks or entire albums directly to active playlists or play immediately.
- **Full Metadata Support** — Title, Artist, Album, Composer, Work, Track/Disc number, Date, Genre, Label, ISRC, UPC, Copyright, Performers & Credits, and ReplayGain.
- **Hi-Res Audio Streaming** — streams up to 192 kHz / 24-bit FLAC depending on your subscription.
- **Direct URL Playback** — drag and drop or paste Qobuz links:
  - Track URLs: `https://open.qobuz.com/track/<id>`
  - Album URLs: `https://play.qobuz.com/album/<id>`, `https://open.qobuz.com/album/<id>`
  - Playlist URLs: `https://play.qobuz.com/playlist/<id>`, `https://open.qobuz.com/playlist/<id>`, `https://www.qobuz.com/<locale>/playlists/<slug>/<id>`
- Tracks are saved as `qobuz://track/<id>` URIs compatible with foobar2000 playlist files (`.fpl`, `.m3u8`).

---

## Requirements

- **Operating System**: Windows 10 or Windows 11 (32-bit or 64-bit)
  - *Note: Linux works through Wine. macOS functionality is unknown and not supported.*
- **foobar2000**: v2.0 or newer (32-bit or 64-bit)
- **Qobuz Account**: A valid Qobuz account (Studio or Sublime subscription required for lossless CD quality / Hi-Res FLAC).

---

## Configuration

Open **File → Preferences → Tools → Qobuz**.

### 1. Auth token (required)

The Auth Token identifies your Qobuz account:

1. Log in to the [Qobuz web player](https://play.qobuz.com/) in your browser.
2. Open developer tools (**F12**) → **Application** (or Storage) tab → **Local Storage** → `https://play.qobuz.com`.
3. Locate the key `user_auth_token` and copy its value.
4. Paste the token into the **Auth token** field in foobar2000 Preferences and click **Apply**.

*(Alternatively, if you use [qobuz-dl](https://github.com/Sei969/qobuz-dl), the token can be found in `~/.config/qobuz-dl/config.ini` under `auth_token`.)*

### 2. Audio quality

Select your preferred maximum streaming quality:

| Setting | Format ID | Details |
|---|---|---|
| **Studio Master** | 27 | 24-bit FLAC, up to 192 kHz |
| **Hi-Res** | 7 | 24-bit FLAC, up to 96 kHz |
| **CD Quality** | 6 | 16-bit FLAC, 44.1 kHz |
| **MP3 320 kbps** | 5 | 320 kbps MP3 |

### 3. Max search results

Set the maximum number of items returned per search query (default: 1,000, range: 1 to 1,000). Qobuz returns no more than 1,000 per search.

### 4. Advanced overrides (optional)

The plugin automatically extracts its `app_id` and signing secrets from the Qobuz web player at runtime. These fields can normally remain blank unless automatic scraping fails.

### 5. Qobuz Hearted and 'Local' Library

Open **File → Preferences → Tools → Qobuz → Library**.

![Library settings page](screenshots/libraryConfig.png)

1. Choose a **Library folder** and click **Apply**. Your normal music folder works. You can also just add an album, and the plugin asks for the folder.
2. Add the same folder under **Preferences → Media Library**, unless it is there already. The plugin offers to open that page when it is needed.

The plugin makes a `Qobuz` folder inside it when something is first saved. Everything sits together there:

- **What you hearted on Qobuz.** Hearts you add in foobar2000 are saved at once, for the kinds you tick below. Hearts you made in Qobuz itself come in when you click **Sync now** or use **View → Qobuz → Sync hearts to library**.
- **Albums you picked yourself** with **Add Album to Library**. Syncing never removes these.

The files are small links to Qobuz, not music files. The music always streams.

To see why a track is there, add a playlist column with the pattern `%qobuz_source%`. It says `hearted`, `added` or both. `qobuz_source IS added` lists the ones you added.

The page says so when foobar2000 does not watch the folder yet.

Tick which hearts to copy, in any mix. Hearting one of these kinds in foobar2000 saves it here at once. Use **Sync now** for hearts you made in Qobuz itself.

- **Albums** - each album you hearted.
- **Artists** - everything a hearted artist released. Releases they only guest on are left out. The first sync can take several minutes.
- **Songs** - single songs, without the rest of the album. A song is skipped when its album or the same recording is already in the library.

Unheart something, or untick its box, and the next sync removes it. With every box unticked, the sync asks first. An album you also added yourself stays, and its files do not move unless your folder structure uses `%qobuz_source%`. Syncing never changes your Qobuz account.

The sync looks up each album or song before removing it. Anything Qobuz withdrew stays, marked as unavailable. A withdrawn song only makes way for the same recording on another release you hearted. Use **Remove from Qobuz Library** to delete it.

When you apply a change here, the plugin asks once whether to finish it: move your `Qobuz` folder to the new place, match it to the new structure, sync, or all of these. It never merges two libraries. If the new place already has a `Qobuz` folder or is on another drive, yours stays where it is and the plugin says so. Move it there yourself, and it carries on from there.

- **Rebuild folders** moves saved albums to match a changed structure.
- **Refresh details** downloads every album's details again.
- To work on part of the library, right-click an artist, album or whole branch in Album List and open **Qobuz**:
  - **Update from Qobuz** refreshes only what you selected.
  - **Get New Releases by This Artist** adds the releases you do not have. They count as added by you, so syncing never removes them.
  - **Remove from Qobuz Library** deletes the selected albums, after asking. It also unhearts them on Qobuz, for the kinds you ticked, or the next sync would bring them back. If your hearts cannot be read, it removes nothing. If **Artists** is ticked, albums by an artist you hearted come back until you unheart the artist on Qobuz.
  - All three work on the current library folder. They leave files anywhere else alone and say so.
- Playlists keep working when the plugin moves or renames files. They lose files you move yourself.

### 6. Play reports

*Please support the artists you listen to!*

Open **View → Qobuz → Play reports...**. Nothing is reported unless you tick it.

![Play reports settings page](screenshots/playReports.png)

- **What you play** - sent once you heard half the track, or 4 minutes. Holds the Qobuz track number, the time it started, the audio quality and your account number.
- **How long you listened** - sent when a track ends. Holds the code Qobuz gave that stream, the start time, the seconds you heard, and the name and version of this plugin. Three more fields are always the same: an empty session code, online: yes and local file: no.

Each has a link on the page that shows the message. **Tick both to give artists the best chance of being credited.** Qobuz's own player sends both, and [Qobuz's instructions from 2018](https://web.archive.org/web/20180611030533/https://github.com/Qobuz/api-documentation#reporting-of-audio-streams) said apps must report every play. Qobuz does not say how it counts plays. Either way, Qobuz can see which tracks it streams to you. A report that cannot be sent is kept and tried again. If Qobuz took it but its answer got lost, it is sent twice.

### Something not working?

Tick **Detailed log** on the Qobuz settings page and try again. **View → Console** then shows every request to Qobuz and what each sync did. It leaves out your token, account number and stream codes. It does show your searches and library folder.

### Tracks that stop playing

Qobuz can withdraw albums and tracks. It then sends a 30-second sample instead of the track. The plugin treats a sample as a failed track and checks that one album with Qobuz.

- Withdrawn tracks stay in your library, marked as unavailable. You get one notification message per album.
- To see them, add a playlist column with the pattern `%qobuz_status%`. It says `unavailable`, or nothing.
  - Configure and use the plugin "Skip Track", `foo_skip`, to avoid playback errors.
- To list them, search the library for `qobuz_status IS unavailable`.
- If Qobuz brings a track back, **Update from Qobuz** clears the mark. So does playing it.

### Folder structure explained

The **Folder structure** box is a recipe for naming folders and files. The plugin fills it in for every track.

- `%name%` is a blank to fill in. `%album artist%` becomes `Avicii`.
- `/` starts a new folder. The part after the last `/` is the file name.
- `[ ]` hides whatever is inside when the detail is missing. `[%label% - ]` leaves no stray dash.
- `$left(%date%,4)` keeps the first 4 characters, so `2013-09-13` becomes `2013`.
- `$num(%tracknumber%,2)` pads to 2 digits, so track `1` becomes `01` and sorts before `10`.
- Anything else is typed as it is.

The default, piece by piece:

| Piece | Result |
| --- | --- |
| `%album artist%/` | `Avicii\` |
| `[$left(%date%,4) - ]%album%/` | `2013 - True\` |
| `[$if(%totaldiscs%,%discnumber%-,)]` | `2-` for disc 2 of a set, nothing for a single disc |
| `$num(%tracknumber%,2) - %title%` | `01 - Wake Me Up` |

Recipes to copy:

| Structure | Result |
| --- | --- |
| `%genre%/%album artist%/%album%/$num(%tracknumber%,2) - %title%` | `Dance\Avicii\True\01 - Wake Me Up` |
| `%album artist% - %album%/$num(%tracknumber%,2). %title%` | `Avicii - True\01. Wake Me Up` |
| `$left(%date%,4)/%album artist% - %album%/$num(%tracknumber%,2) - %title%` | `2013\Avicii - True\01 - Wake Me Up` |
| `$upper($left(%album artist%,1))/%album artist%/%album%/$num(%tracknumber%,2) - %title%` | `A\Avicii\True\01 - Wake Me Up` |
| `%label%/%album artist% - %album%/$num(%tracknumber%,2) - %title%` | `PRMD\Avicii - True\01 - Wake Me Up` |

Blanks you can use: `%album artist%`, `%artist%`, `%album%`, `%title%`, `%tracknumber%`, `%discnumber%`, `%totaldiscs%`, `%date%`, `%genre%`, `%label%`, `%composer%`.

The line under the box shows the result as you type. Click **Apply**, and the plugin offers to move the albums you already have. **Reset page** brings the default back, and clears the library folder box too.

---

## Usage Guide

1. **Open Search Dialog**:
   - Go to **View → Qobuz → Search…**
   - Type in keywords (artist, album, track title) and press **Enter** or click **Search**.
2. **Browse Results**:
   - The dialog defaults to **Albums** mode. Switch to **Tracks** mode anytime.
   - Click column headers (e.g. Year, Quality, Title) to sort results.
   - Click **▼ Narrow results** to filter the list. **Clear** resets the filters.
3. **Context Menu (Right-Click)**:
   - **Add to Playlist**: Appends selected track or album tracks to the active playlist.
   - **Play Now**: Adds and immediately begins playback.
   - **Add Album to Library**: Saves the album in your Qobuz library folder.
   - **Heart Track**, **Heart Album**, **Heart Artist**: Hearts it on your Qobuz account.
   - **Album Properties...**: Opens the comprehensive album inspection dialog.
   - **Track Properties...** *(Tracks mode)*: Opens track properties.
   - **Show Album Art**: Opens the high-resolution cover art viewer.
   - **Open in Web**: Opens the track or album on the Qobuz website.
   - The buttons below the list and the album and track windows offer the same actions. So does **Qobuz** in foobar2000's own right-click menu, except **Add to Playlist** and **Play Now**.
4. **Drill-down into Albums**:
   - In Albums mode, double-clicking an album loads all of its tracks into the search list.

### Search as a dedicated panel/tab

In the default interface:

1. Turn on **View → Layout → Enable layout editing mode**.
2. Right-click your playlist, choose **Replace UI Element...** and pick **Tabs**. Your playlist becomes the first tab.
3. Right-click the tab bar and choose **Add New Tab**.
4. Right-click the empty tab, choose **Add New UI Element...** and pick **Qobuz Search** under **Utility**.
5. Turn layout editing mode off.

In Columns UI:

1. Open **Preferences → Display → Columns UI → Layout**.
2. Right-click a **Tab stack**, or add one with **Insert panel → Splitters**.
3. Choose **Insert panel → Panels → Qobuz Search**.
4. Click **Apply**.

---

## Building on Windows

### Prerequisites

- Visual Studio 2022 (Community, Professional, or Build Tools) with the "Desktop development with C++" workload
- CMake ≥ 3.24
- Windows 10/11 SDK (version 10.0.19041.0 or newer)
- C++20 support (required by foobar2000 SDK)

The foobar2000 SDK, the Columns UI SDK and the JSON library are automatically downloaded and extracted into `.deps/` during CMake configuration.

### Build Commands

Open a command prompt (or PowerShell) in the repository root:

#### 64-bit (x64) Release Build:
```bat
cmake -B build-msvc -A x64
cmake --build build-msvc --config Release
:: Output: build-msvc/Release/foo_qobuz.dll
```

#### 32-bit (x86) Release Build:
```bat
cmake -B build-msvc-x86 -A Win32
cmake --build build-msvc-x86 --config Release
:: Output: build-msvc-x86/Release/foo_qobuz.dll
```

### Packaging `.fb2k-component`

To build the dual-architecture `.fb2k-component` distribution package:

```bat
cmake -DFOO_DLL="build-msvc/Release/foo_qobuz.dll" ^
      -DEXTRA_DLL="build-msvc-x86/Release/foo_qobuz.dll" ^
      -DOUTPUT="foo_qobuz.fb2k-component" ^
      -DARCH_X86=FALSE ^
      -P cmake/package_component.cmake
```

## Building on Linux

Needs CMake 3.24 or newer, make, LLVM with clang-cl, lld-link and llvm-rc, and [xwin](https://github.com/Jake-Shadle/xwin). The first command downloads the Windows SDK, and `--accept-license` accepts Microsoft's licence for it.

```sh
xwin --accept-license --arch x86 --arch x86_64 --cache-dir .deps/xwin-cache splat --output .deps/xwin
cmake --preset linux-cross
cmake --build build-clang --parallel
cmake --preset linux-cross-x86
cmake --build build-clang-x86 --parallel
cmake -DFOO_DLL=build-clang/foo_qobuz.dll -DEXTRA_DLL=build-clang-x86/foo_qobuz.dll -DOUTPUT=foo_qobuz.fb2k-component -DARCH_X86=FALSE -P cmake/package_component.cmake
```

## Tests

The tests were vibecoded. They are new in this fork, to account for the library integration, and also cover search, hearts and play reports.

The unit tests run on Linux only. They need CMake and a C++20 compiler, but not foobar2000. GitHub runs them on every push to `main`, every pull request and every release.

```sh
cmake -S tests -B build-tests
cmake --build build-tests
ctest --test-dir build-tests
```

The end-to-end test syncs the albums and songs you hearted, but not artists, in a throwaway foobar2000. It checks that every saved track is listed. It only reads your Qobuz account.

- It needs PowerShell 7.4, sqlite3, an installed 64-bit foobar2000, and a file with your auth token. On Linux it also needs Wine.
- It looks for foobar2000 in `Program Files`, or in `/usr/share/foobar2000` on Linux. Add `-Foobar <folder>` if yours is elsewhere.
- Your account needs at least one hearted album or song.
- On Windows, close foobar2000 first.
- `-Dll` is the 64-bit plugin you built. On Windows that is `build-msvc/Release/foo_qobuz.dll`.

```sh
pwsh tests/end_to_end.ps1 -Dll build-clang/foo_qobuz.dll -TokenFile token.txt
```

---

## Installation

1. Download `foo_qobuz.fb2k-component` from [Releases](../../releases).
2. In foobar2000, open **File → Preferences → Components**.
3. Click **Install…** and select the file.
4. Click **OK** and restart foobar2000.
5. Go to **File → Preferences → Tools → Qobuz** to enter your Auth Token.

---

## Acknowledgments

Special thanks to the original author, **Carl Kittelberger (icedream)**, for creating the original plugin foundation and sharing it with the open-source community.

Thanks to **[yasudaz](https://github.com/yasudaz/fb2k-qobuz-plus)**, whose fork added the search window, the album and track details, the cover viewer and support for Qobuz's current web player.

---

## Confessions

Yes, features in this repo, `foo_qobuz_plus_plus`, were vibe-coded (AI).

---

## License

This project is licensed under the **GNU General Public License v3.0 or later** ([GPL-3.0-or-later](LICENSE)).

It contains [JSON for Modern C++](https://github.com/nlohmann/json), Copyright (c) 2013-2023 Niels Lohmann, under the [MIT License](https://github.com/nlohmann/json/blob/v3.11.3/LICENSE.MIT).

*Qobuz is a registered trademark of Xandrie SA. This project is an independent community development and is not affiliated with or endorsed by Qobuz.*
