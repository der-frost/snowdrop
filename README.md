# snowdrop

*English version: scroll down to [English](#english).*

Ein kleines Dock für OBS Studio. Bild oder Video draufziehen, und es ist sofort im Stream, über allen Szenen. Klick darauf, und es ist wieder weg. Du musst keine Quellen anlegen und hinterher nichts aufräumen.

<img src="docs/demo.webp" width="560" alt="Ein Bild und ein Video werden aufs Dock gezogen und erscheinen sofort im Stream">

## Was es kann

- Dateien vom Rechner reinziehen, Bilder auch direkt aus dem Browser
- Position und Größe einmal festlegen, danach gelten sie immer
- Sofort live, oder auf Wunsch erst nach einem Klick. Bis dahin bleibt stehen, was gerade läuft
- Klick entfernt, Rechtsklick entfernt auch, was noch wartet
- Vorschaubild im Dock, auch bei Videos
- Videos verschwinden am Ende von selbst oder laufen in Schleife
- Videos bekommen einen eigenen Kanal im Audiomixer, solange sie laufen, mit einstellbarer Standard-Lautstärke
- Hinweis im Dock, wenn es eine neue Version gibt. Dafür fragt das Plugin beim Start von OBS einmal bei GitHub nach, das lässt sich in den Einstellungen abschalten
- Elf Sprachen, passend zur Sprache von OBS: Deutsch, Englisch, Spanisch, Französisch, Portugiesisch, Italienisch, Polnisch, Russisch, Japanisch, Chinesisch und Koreanisch

## Was aus dem Browser geht

| Geht | Geht nicht |
| --- | --- |
| Bilder auf Webseiten (PNG, JPG, GIF, WebP, AVIF) | YouTube, Twitch, TikTok und ähnliche Videoseiten |
| Google-Bildersuche | SVG-Grafiken |
| Direkte Links zu Bild- und Videodateien (MP4, WebM), bis 500 MB | Bilder, für die man angemeldet sein muss |

Wenn etwas nicht geht: speichern und die Datei reinziehen. Für YouTube nimmst du eine Browserquelle.

## Einrichten

Du brauchst OBS Studio 33.0.1 oder neuer.

**Windows:** ZIP entpacken und den Ordner `snowdrop` nach `C:\ProgramData\obs-studio\plugins` verschieben. OBS nicht als Administrator starten, sonst blockiert Windows das Reinziehen.

**Mac (ab macOS 13, Intel und Apple Silicon):** ZIP entpacken und `snowdrop.plugin` nach `~/Library/Application Support/obs-studio/plugins` verschieben. Das Plugin ist nicht von Apple signiert. Erlaube es deshalb beim ersten Start unter Systemeinstellungen > Datenschutz & Sicherheit und starte OBS neu. Auf Apple Silicon ist es noch nicht getestet, Rückmeldungen sind willkommen.

**Linux (Arch und ähnlich aktuelle Systeme):** Archiv entpacken und den Ordner `snowdrop` nach `~/.config/obs-studio/plugins` verschieben. Bisher nur automatisch getestet, Rückmeldungen sind willkommen. Auf Systemen mit älteren Bibliotheken wie Ubuntu läuft die fertige Version wahrscheinlich nicht, und für OBS als Flatpak ist sie nicht gedacht. Dort hilft nur, selbst zu bauen.

Danach OBS starten und im Menü „Docks“ **snowdrop** einschalten.

## Selbst bauen

Grundlage ist [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate).

- **Mac:** `bash build-mac.sh` baut gegen das installierte OBS. Nötig sind Apples Kommandozeilen-Werkzeuge (`xcode-select --install`). Header von OBS und Qt lädt das Skript beim ersten Mal selbst herunter. Auf einem Intel-Mac klappt das, auf Apple Silicon ist es noch nicht getestet. Wenn etwas nicht klappt, bitte als [Issue](https://github.com/der-frost/snowdrop/issues) melden.
- **Linux:** `bash build-linux.sh` baut gegen das installierte OBS. Welche Pakete nötig sind, steht oben im Skript.
- **Windows:** `build.ps1`, erwartet das OBS-SDK und die Abhängigkeiten in `C:\obs-build`.
- **Mac-Version unter Windows bauen:** `build-mac.ps1` mit Zig, für Intel und Apple Silicon zusammen.

Auf Mac und Linux richtet `--install` das Plugin gleich ein.

## Lizenz

GPL-2.0-or-later, siehe [LICENSE](LICENSE).

---

## English

A small dock for OBS Studio. Drop an image or video on it and it is on stream right away, above all scenes. Click it and it is gone. No sources to create, nothing to clean up afterwards.

<img src="docs/demo.webp" width="560" alt="An image and a video are dropped on the dock and appear on stream right away">

### Features

- Drop files from your computer, or images straight from the browser
- Position and size are set once and then always apply
- Goes live immediately, or only after a click if you prefer. Until then, whatever is live stays
- Click removes it, right-click also removes what is still waiting
- Preview picture in the dock, for videos too
- Videos disappear when they end, or loop
- Videos get their own channel in the audio mixer while they play, with an adjustable default volume
- A note in the dock when there is a new version. For this the plugin asks GitHub once when OBS starts, you can turn it off in the settings
- Eleven languages, following the language of OBS: German, English, Spanish, French, Portuguese, Italian, Polish, Russian, Japanese, Chinese and Korean

### What works from the browser

| Works | Does not work |
| --- | --- |
| Images on web pages (PNG, JPG, GIF, WebP, AVIF) | YouTube, Twitch, TikTok and similar video sites |
| Google image search | SVG graphics |
| Direct links to image and video files (MP4, WebM), up to 500 MB | Images that need a login |

If something does not work, save it and drop the file. For YouTube, use a browser source.

### Install

Needs OBS Studio 33.0.1 or newer.

**Windows:** Unzip and move the folder `snowdrop` to `C:\ProgramData\obs-studio\plugins`. Do not run OBS as administrator, Windows blocks drag and drop then.

**macOS 13 or newer (Intel and Apple Silicon):** Unzip and move `snowdrop.plugin` to `~/Library/Application Support/obs-studio/plugins`. The plugin is not signed by Apple, so allow it once under System Settings > Privacy & Security and restart OBS. Not tested on Apple Silicon yet, feedback is welcome.

**Linux (Arch and similarly up-to-date systems):** Unpack and move the folder `snowdrop` to `~/.config/obs-studio/plugins`. Only tested automatically so far, feedback is welcome. The ready-made build will probably not run on systems with older libraries such as Ubuntu, and it is not meant for the Flatpak version of OBS. You have to build it yourself there.

Then start OBS and turn on **snowdrop** in the Docks menu.

### Building

Based on [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate).

- **macOS:** `bash build-mac.sh` builds against the installed OBS. It needs Apple's command line tools (`xcode-select --install`). The script downloads the OBS and Qt headers on the first run. This works on an Intel Mac and has not been tested on Apple Silicon yet. If something fails, please open an [issue](https://github.com/der-frost/snowdrop/issues).
- **Linux:** `bash build-linux.sh` builds against the installed OBS. The packages it needs are listed at the top of the script.
- **Windows:** `build.ps1`, expects the OBS SDK and dependencies in `C:\obs-build`.
- **Building the macOS version on Windows:** `build-mac.ps1` with Zig, for Intel and Apple Silicon in one file.

On macOS and Linux, `--install` also sets up the plugin.

### License

GPL-2.0-or-later, see [LICENSE](LICENSE).
