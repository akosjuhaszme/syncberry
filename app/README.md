# SyncBerry (v0.17.0): how the sync behaves

TickTick ↔ BlackBerry 10 Remember, Notion ↔ Remember, and iCloud → Remember (new notes both ways). Native Cascades app.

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
- **Approval:** the app lists the title of every entry that waits for your approval and what would happen to it. "also in Notion" means that a note from Notion has the same title.
- **Deleted lists:** if a whole TickTick list is gone, its entries are deleted from the phone only after your approval.
- **Interrupted syncs:** the phone may pause or close the app in the middle of a sync. A paused background sync starts again as soon as the phone lets it run, usually when the next one is due. The next sync logs where a closed one stopped and does the work again.
- **Errors:** a connection that is not made within 15 seconds is given up. Reading is repeated once if TickTick's server answers with a temporary error (HTTP 5xx). Writing is never repeated blindly.
- **Keys:** R sync now, T top, B bottom. The Active Frame shows the last sync and how many changes wait for your approval (never their titles).
- **Log:** `log.txt` in the app's own folder on the phone, written by both programs.

Build: `.github/workflows/remembersync.yml`. bb10-build compiles, and the BlackBerry 10.3.1 SDK makes the package, because bb10-build's packager leaves out the background program.

## Notion

- **From Notion:** pages shared with your Notion connection are in the folder `Notion` under Notes in Remember (`Notion Notes` if the phone refuses that name). They are never sent to TickTick. (0.12.0 made it a folder for tasks. The app moves everything, with edits and unsent notes, into one for notes and removes the old one, `Notion (old)`, once it is empty. Entries with attachments stay there until you move them.)
- **Content:** plain text. Checkboxes, lists, tables, code and links stay readable; images and files appear only as `[image]` or `[file]`. Subpages are notes of their own. Database entries arrive without their properties. A note holds up to 20,000 characters.
- **DayBerry:** the journal app can ask for the Notion key, so that it has to be entered only once. SyncBerry gives it only after you tap Allow, each time, and only to DayBerry. The journal is a database in Notion; uncheck "DayBerry Journal" under *Choose what to sync* if its entries should not come to Remember too.
- **Edited on the phone:** the title and text go to Notion if the connection has the "Update content" capability. Only the changed characters or lines are replaced, so formatting elsewhere stays. `☐`, `☑` and `- ` at the start of a line become checkboxes and bullets.
- **Not sent:** changes to links, mentions, images, tables or subpage lines, pages too long for one note, and an edit that removes most of the text. The log says why, and the edit stays on the phone.
- **Changed on both sides:** Notion wins and the phone's version is kept as a copy.
- **Many at once:** more than five edited notes need your approval.
- **New notes:** a note added to the folder `Notion` becomes a page in Notion with the next sync and stays where it is. In the built-in "Unfiled Entries - Notes" folder, a note with `#notion` in its text is sent too; that is also the way if the phone makes no folder for notes (the log says so; notes then start with a line that names their service). Remember's own tags cannot be read or set by apps. Settings > *Where new Notion notes go* offers your databases, pages and the top of the Private section, and shows the current place. Until you choose, a page called "SyncBerry" is used if there is one, or else the database or page called "Notes" at the top level. "Notes" is only used by itself if you are the only person in the workspace and there is just one, because Notion does not tell apps whether it is private; otherwise the app asks. Without any of these, new notes go to the top of the Private section, or with an internal connection under the only top-level page shared with it. In a database only the title and the text are filled in. Needs the "Insert content" capability. Entries with attachments are not sent.
- **Which token:** a personal access token sees every page you can see, new ones too. An internal connection sees only the pages shared with it, and their subpages.
- **Pages that could not be read** are named in the log, with the reason.
- **Deleted on the phone:** the page stays in Notion and does not come back, unless you choose "Bring back entries deleted here".
- **Moved to Notion's trash:** the note is deleted from the phone, unless you edited it there or attached something. A page that is no longer shared stays on the phone.
- **Many pages:** Notion allows about three requests a second, so the first sync can take several rounds. Up to 1,000 pages are listed, newest first.
- API version 2026-03-11, with Notion's enhanced markdown (`src/Notion*`).

## Choosing what to sync

Right after a service is connected, and later under ⋮ > *Choose what to sync*, the app lists the TickTick lists, the top pages and databases in Notion, the Apple Reminders lists and the Apple Notes folders.

- **Until you choose,** a newly connected service is not synced, also after disconnecting and connecting it again if you had not chosen before. The first page says so in red, and its main button opens the choice.
- **Check mark:** comes to the phone, with everything in it (subpages, database entries, subfolders).
- **"Sync new ones too":** on, a list or page made later comes by itself; off, only what has a check mark comes, and the log names new ones that stay out. A folder made inside another one follows that one.
- **Taking a check mark away** deletes the entries from the phone, never from the service. An entry that was changed on the phone or has an attachment stays.
- **Unclear cases:** if Notion does not say what a page is in, the page is neither brought nor deleted.
- Code: `src/SyncChoice.*`, `Tree` in `src/NotionFetch.cpp`.

## iCloud (Apple Reminders and Notes)

- **New notes:** a note added to the folder `iCloud Notes`, or with `#icloud` in its text in the built-in notes folder, becomes a note in iCloud's default folder, up to 60 KB of plain text. The phone chooses the note's id before sending it, so a lost answer cannot create it twice.
- **Otherwise one way:** nothing that exists in iCloud is ever changed. What you edit, tick off or delete on the phone stays on the phone.
- **Reminders:** each list gets a folder `iCloud: <list>`, with title, notes and due date. Only open reminders arrive; one completed in iCloud is completed in Remember too. A repeating one starts with a line such as `Repeats every week on Mon`; its date moves on when it is completed in iCloud, and it is then open again here. Lists shared by others, alerts, subtask nesting, tags and pictures are left out.
- **Notes:** plain text in the folder `iCloud Notes` under Notes in Remember. Checklists and bullets are kept, tables, pictures and tags show as `[attachment]`. Locked notes are never read. Notes can be left out in Settings.
- **Changed on both sides:** iCloud wins and the phone's text is kept as a note.
- **Deleted in iCloud, or locked there:** deleted from the phone too, unless you edited it there. This only happens when Apple says so for that very entry, never because it is missing from a list.
- **Deleted on the phone:** does not come back, unless you choose "Bring back entries deleted here".
- **Sign-in:** the password is proved to Apple without being sent (SRP) and is kept in memory only until the sign-in is complete. The session is stored in `icloud.json` in the app's own folder, readable only by the app (and by root). It opens your iCloud data until it ends, so sign out if you lend the phone.
- **Session ended:** the background program notifies you once, and TickTick and Notion go on syncing.
- **Not supported:** security keys, Advanced Data Protection, accounts on Apple's servers for mainland China.
- Code: `src/Icloud*`; facts about the web services come from pyicloud (MIT).

## Backup of Remember

Settings > *Back up tasks and notes* writes every folder and entry (tasks and notes, title, due date, text) into one text file in `Documents/SyncBerry backup`. It is a safety copy to read or copy from; the app cannot load it back, and attachments are only counted. The file is not encrypted. It needs the *Shared Files* permission; syncing works without it.

## TLS

BB10's built-in TLS stack (Qt 4.8 + system OpenSSL) fails the handshake with `api.ticktick.com`.
SyncBerry therefore makes its HTTPS calls with a bundled [Mbed TLS](https://github.com/Mbed-TLS/mbedtls)
3.6 LTS (TLS 1.2 + 1.3, Apache-2.0), see `src/TlsHttp.*`. CI checks it out into `app/3rdparty/mbedtls`.
Certificates are verified against Mozilla's root list in `assets/cacert.pem`.

## License

MIT, see [LICENSE](../LICENSE). Bundled: Mbed TLS (Apache-2.0) and the Mozilla root list (MPL-2.0).
