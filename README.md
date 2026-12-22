<p align="center"><img src="assets/logo.png" width="128" alt=""></p>

<h1 align="center">Cavea Star</h1>

<p align="center">Unofficial native app for <a href="https://cavea.plus">Cavea Plus</a> on LG webOS TVs.</p>

Not affiliated with Cavea Plus; you need your own account. Tested on webOS 26 (LG OLED C6) only.

Protected video is unlocked only by the TV's own Widevine system; the app does not bypass copy protection.

## Features

- Films and Series with filters and sorting, and search in Georgian or English
- Continue Watching and progress shared with the Cavea website
- Watchlist, shared with the Cavea website
- Profiles, your plan, and the devices signed in to your account
- Subtitles with adjustable look and delay, audio language, picture quality, episodes list, skip intro and next episode in the player
- Home Studio and Player Studio: colour, poster size, clock, subtitle look, seek step, skip intro
- Magic Remote pointer and wheel
- App language: English or Georgian
- No tracking, and your password is never stored

In the player, ← → seek 10 s, faster while held. Player Studio sets the step, from 5 to 30 s.

## Install

You need [Developer Mode](https://www.webosbrew.org/devmode) or a rooted TV. Developer Mode removes its apps
after 1000 hours unless you reset the timer in LG's Developer Mode app.

**Homebrew Channel:** in [Homebrew Channel](https://github.com/webosbrew/webos-homebrew-channel)'s Settings,
choose **Add repository**, enter this address, then install Cavea Star from the list:

```
https://dimosaur.github.io/cavea-star-webos/api/apps.json
```

**By hand:** install the `.ipk` from [Releases](https://github.com/dimosaur/cavea-star-webos/releases) with
[webOS Dev Manager](https://github.com/webosbrew/dev-manager-desktop).

To build it yourself, see [docs/build.md](docs/build.md).

## Reporting a bug

Turn on **Debug log** in Settings > About, make the bug happen again, and attach the app's `app.log` to
an [issue](https://github.com/dimosaur/cavea-star-webos/issues). With Developer Mode it is in
`/media/developer/apps/usr/palm/data/io.github.dimosaur.caveastar/`. It has no password, e-mail or session, but can show
what was played.

## Credits

Based on [StremioOrigin](https://github.com/stremio-origin/webos), modified. Streaming by Kodi's
[inputstream.adaptive](https://github.com/xbmc/inputstream.adaptive), patched for webOS 26. Everything else used is in
[NOTICE.txt](native/licenses/NOTICE.txt).

[GPL-3.0](LICENSE)
