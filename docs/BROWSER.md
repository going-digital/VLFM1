# VLFM1 in the browser

The static site in this directory uses the same `.fwsc` file for emulation and installation. Build a package locally from your VLFM1 inputs, or use a package you already have.

## Play the firmware

The embedded [fm1-emu](https://joakimeriksson.github.io/fm1-emu/) runs the target firmware binary, emulating the FM-1 CPU, display, panel, audio and MIDI input. Choose **Open .fwsc…**, select your VLFM1 package and press **Start**. Choose your controller under **MIDI in** and use the breath CC configured in VLFM1.

The browser emulator is a playback and UI check. Its clock setting goes up to 240 MHz, so use the physical FM-1 for 360 MHz timing and for hardware features such as Bluetooth audio. For a build cleared for public distribution, fm1-emu also supports direct package links via `?package=HTTPS_URL&name=VLFM1` when the server permits cross-origin reads. [fm1-emu developer guide](https://joakimeriksson.github.io/fm1-emu/dev/)

## Install over USB MIDI

Open the site in Chrome or Edge using HTTPS or localhost. Connect the FM-1 by USB in device mode, choose the local VLFM1 package, and select **Connect over MIDI**. Allow SysEx access, choose the FM-1 port, then confirm **Install firmware**. The installer checks the package and displays its SHA-256 before the write. It uses the classic transfer supported by the pinned fm1-base updater.

If the Felucca update loader is waiting after an interrupted install, use the same package to resume. A unit running M-VAVE FM1 Open needs the stock recovery procedure first. [Existing recovery instructions](../USER_MANUAL.md#install-or-update) · [fm1-base updater source](https://github.com/charlesvestal/fm1-base/blob/2bb8e74f2962475eeeefd5179420bd8d73a3da6c/web/fm1ota.js)

## Publish or preview

To preview the site locally, run `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs` from the repository root and open [the local page](http://127.0.0.1:8000/).

Set the GitHub Pages source to **GitHub Actions** and run **Publish browser tools**. The workflow stages the HTML, CSS and JavaScript from `docs/` along with the updater license. Visitors select their own local firmware package. A private personal repository requires GitHub Pro for Pages, and its published site is public. [GitHub Pages publishing sources](https://docs.github.com/en/pages/getting-started-with-github-pages/configuring-a-publishing-source-for-your-github-pages-site) · [Pages visibility](https://docs.github.com/en/enterprise-cloud@latest/pages/getting-started-with-github-pages/changing-the-visibility-of-your-github-pages-site) · [Installer source and license](vendor/fm1-base/SOURCE.md)

## Existing alternatives

The fm1-base WebAssembly simulator recompiles the C application with a browser platform layer. It is useful for application and panel tests. This site uses fm1-emu so it can run the same package that is installed on the physical unit. The Felucca web installer is an example of fm1-base's updater deployed on GitHub Pages. [fm1-base](https://github.com/charlesvestal/fm1-base) · [Felucca installer](https://hugelton.github.io/Felucca/webapp/installer/)
