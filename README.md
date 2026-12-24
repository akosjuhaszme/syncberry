# SyncBerry

Native BlackBerry 10 (Cascades) app that syncs [TickTick](https://ticktick.com/) with **Remember**, the task and note app built into the phone. No new to-do app to learn: your tasks and notes show up where BlackBerry already keeps them.

**A rooted BlackBerry 10 phone with Development Mode is required.** BlackBerry's signing servers are gone, so SyncBerry can only be installed as an unsigned development `.bar`.

Status: **alpha**, developed and tested on a BlackBerry Passport (OS 10.3.3). The app's interface is in Hungarian only for now.

<p>
  <img src="docs/screenshots/remember-lists.png" width="360" alt="TickTick lists as folders in Remember">
  <img src="docs/screenshots/remember-tasks.png" width="360" alt="TickTick tasks in Remember, with one task greyed out">
</p>

TickTick lists and tasks in the phone's own Remember app.

## What it does

Confirmed on the phone:

- Tasks and notes arrive from TickTick in Remember. Each task list gets its own folder, named `TickTick: <list>`; notes go into the built-in Notes folder.
- TickTick tags arrive as a `#tag` line at the end of the entry's text.
- Completing a task, editing its title or text, and deleting it on the phone reach TickTick. Deleted tasks land in TickTick's Trash. Sending changes back is off until you turn it on in the app.

Built, but not separately confirmed on the phone yet:

- New tasks written into a `TickTick: <list>` folder in Remember
- Due dates and tags edited on the phone
- Tasks deleted in TickTick disappearing from the phone
- Asking for approval before many deletions at once

In progress: syncing in the background while the app is closed. For now, open the app to sync.

## Setup

1. Download the `.bar` from the latest successful [remembersync-bar run](https://github.com/akosjuhaszme/syncberry/actions/workflows/remembersync.yml) (artifact `remembersync-dev-bar`, a GitHub login is needed) and sideload it to the rooted phone.
2. In TickTick on the web, create a personal API token (Settings > Account > API Token).
3. Open SyncBerry, enter the token and start a sync. The token is stored on the phone.

Try it with a few unimportant tasks first, because this is an alpha that can change and delete tasks in your TickTick account.

## More

- [app/README.md](app/README.md): how the sync behaves in detail (Hungarian)
- [FEASIBILITY.md](FEASIBILITY.md): the original research (Hungarian)
- `spike/`: the small test app that first tried out the Remember API

SyncBerry is an independent project and is not affiliated with TickTick or BlackBerry. If you like it, you can [buy me a coffee on Ko-fi](https://ko-fi.com/akosjuhaszme).

## License

[MIT](LICENSE). Bundled: Mbed TLS (Apache-2.0) and the Mozilla root certificate list (MPL-2.0).
