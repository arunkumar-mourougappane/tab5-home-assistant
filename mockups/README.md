# Mockups

Copies of the design mockups that were made as Claude artifacts, saved on 2026-12-25 so the designs outlive the
artifacts. Each folder holds the artifact's own files as they were at the version in the table. The artifacts are
private to the repo owner, so the links below only open for them.

| Folder | What it shows | Artifact version | Files |
|---|---|---|---|
| [thermostat/](thermostat/) | Thermostat dial: mode first, motion, 16 states, the 60 s hold, Off. Matches the firmware (`docs/design/05-implementation-map.md`) | `1798158978-6edd` | `Main`, `States`, `Dial`, `canvas.json` |
| [provisioning-stages/](provisioning-stages/) | Start-up and setup stages on the panel and the phone page, incl. the token QR scan (see `docs/design/07-provisioning.md`) | `1798136020-245f` | 25 |
| [setup-from-web-page/](setup-from-web-page/) | Setup from a web page: panel screens, desktop and phone pages | `1797975789-0318` | 18 |
| [ux-mockups/](ux-mockups/) | The first full set: provisioning, dashboard and a design spec (`docs/design/README.md`) | `1797877702-1c75` | 4 |
| [first-run-setup/](first-run-setup/) | First-run setup portal and sleep screen | `1794607397-b8f2` | 4 |
| [device-control-sheets/](device-control-sheets/) | Control sheets for devices | `1797874303-f2a5` | 1 |
| [motion-alternatives/](motion-alternatives/) | Motion options that were compared | `1797869931-7c56` | 1 |
| [status-ribbon/](status-ribbon/) | Status ribbon symbols and battery | `1797899059-e81c` | 2 |

Artifact links:
[thermostat](https://claude.ai/artifact/G2QJhJiuRuo4EAf6JULxHH),
[provisioning-stages](https://claude.ai/artifact/Xvo5uPcjn2H6cRYXRrVWKn),
[setup-from-web-page](https://claude.ai/artifact/TitNpYkJa8TV9btaSCom6m),
[ux-mockups](https://claude.ai/artifact/PCByhZ6mxxLTJ5en3mj6ZE),
[first-run-setup](https://claude.ai/artifact/KeFi6U6iuAwHrm3UqwThhx),
[device-control-sheets](https://claude.ai/artifact/1zig771wQRzrSrq8LxHtH4),
[motion-alternatives](https://claude.ai/artifact/CdPAfdB8CSQ8BwjYdQB9JZ),
[status-ribbon](https://claude.ai/artifact/HhFjeRxKK5CvHQeNFgB3Ai).

## Opening them

- `index.html` (device-control-sheets, motion-alternatives): a standalone page; open it in a browser.
- `*.dc.html` and `canvas.json` (all the others): the sources of a Claude "Design" artifact. They are not pages
  on their own. They need that artifact's runtime to draw, which is not kept here (about 6 MB of script and
  language files, the same in every artifact). To see one, open the artifact link, or publish these files as
  a new Design artifact.
- These folders were copied byte for byte (file sizes checked against the artifact's file list). Nothing was opened
  or rendered from the copies.

## Notes

- A search found no real credentials: the long token in `setup-from-web-page/Setup.dc.html` is marked
  "placeholder-not-real", and the only addresses are private `192.168.x.x` LAN addresses. Names and the rest of the
  text were not read line by line.
- The firmware, not the mockups, is the source of truth. The thermostat mockup was brought in line with it on
  2026-12-25; the others were not, and some predate decisions in `docs/design/`.
- Not included: "Tab5 Server Mockups", whose title does not say it belongs to this repo.
