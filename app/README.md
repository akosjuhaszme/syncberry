# SyncBerry (v0.5): how the sync behaves

TickTick ↔ BlackBerry 10 Remember, native Cascades app.

- **Sign-in:** personal TickTick API token (web: Settings > Account > API Token), stored on the phone.
- **Folders:** task lists get their own Remember folders (`TickTick: <list>`). NOTE lists, and single notes in task lists (task `kind` = `NOTE`), go into the built-in "Unfiled Entries - Notes" folder.
- **Tags:** a `#tag` line at the end of the entry's text, because the BB10 notebook API cannot handle tags. To tag on the phone, write only `#tag` words in the last line.
- **From TickTick:** a completed task is completed in Remember too, and a deleted one is deleted. Exceptions: an entry you edited on the phone meanwhile stays, one with attachments is only marked completed, and one already completed stays.
- **Sending changes** (off by default): tasks completed in Remember, edited titles, texts, due dates and `#tags` go to TickTick. When you first turn it on, the app tries on throwaway tasks what TickTick allows and uses only that. The result is kept, so turning it off and on or updating the app creates no more test tasks. More than five changes at once need your approval.
- **Deleting on the phone** (when sending is on): the task is deleted in TickTick too, also if it was completed. If it changed in TickTick meanwhile, it comes back to the phone. More than three deletions, at least half of everything at once, repeating tasks and unclear cases need your approval. Until then "Bring back entries deleted here" undoes it. If there is a similar entry on the phone, nothing is deleted in TickTick.
- **New tasks:** what you write into a `TickTick: <list>` folder goes into that TickTick list. Entries that were there before need your approval.
- **Stays on the phone:** the text of tasks with a checklist or description, completing a repeating task and its due date, reminders, and new entries outside the `TickTick: …` folders.
- **Conflicts:** if both sides changed, TickTick wins and the phone's version is kept as a copy.
- **Background sync:** every 30 minutes by default, also while the app is closed (15, 30, 60 minutes or off). A system timer starts `syncberry-headless`, which quits after one sync. Open the app once after an install, because that registers the timer. Changes waiting for approval cause a notification; the background program never approves them.
- **Errors:** reading is repeated once if TickTick's server answers with a temporary error (HTTP 5xx). Writing is never repeated blindly.
- **Log:** `log.txt` in the app's own folder on the phone, written by both programs.

Build: `.github/workflows/remembersync.yml`. bb10-build compiles, and the BlackBerry 10.3.1 SDK makes the package, because bb10-build's packager leaves out the background program.

## TLS

BB10's built-in TLS stack (Qt 4.8 + system OpenSSL) fails the handshake with `api.ticktick.com`.
SyncBerry therefore makes its HTTPS calls with a bundled [Mbed TLS](https://github.com/Mbed-TLS/mbedtls)
3.6 LTS (TLS 1.2 + 1.3, Apache-2.0), see `src/TlsHttp.*`. CI checks it out into `app/3rdparty/mbedtls`.
Certificates are verified against Mozilla's root list in `assets/cacert.pem`.

## License

MIT, see [LICENSE](../LICENSE). Bundled: Mbed TLS (Apache-2.0) and the Mozilla root list (MPL-2.0).
