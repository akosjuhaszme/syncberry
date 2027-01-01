# SyncBerry

Native BlackBerry 10 (Cascades) app that syncs [TickTick](https://ticktick.com/), [Notion](https://www.notion.com/) and iCloud (Apple Reminders and Notes; only new notes are sent there) with **Remember**, the task and note app built into the phone. No new to-do app to learn: your tasks and notes show up where BlackBerry already keeps them.

**A rooted BlackBerry 10 phone with Development Mode is required.** BlackBerry's signing servers are gone, so SyncBerry can only be installed as an unsigned development `.bar`.

Status: **alpha**, developed and tested on a BlackBerry Passport (OS 10.3.3).

<p>
  <img src="docs/screenshots/remember-lists.png" width="360" alt="TickTick lists as folders in Remember">
  <img src="docs/screenshots/remember-tasks.png" width="360" alt="TickTick tasks in Remember, with one task greyed out">
</p>

TickTick lists and tasks in the phone's own Remember app.

## What it does

Confirmed on the phone:

- Tasks and notes arrive from TickTick in Remember. Each task list gets its own folder, named `TickTick: <list>`; notes go into the built-in Notes folder.
- TickTick tags arrive as a `#tag` line at the end of the entry's text.
- Syncing in the background every 30 minutes while the app is closed. Open the app once after installing it.
- Completing a task, editing its title or text, and deleting it on the phone reach TickTick. Deleted tasks land in TickTick's Trash. Sending changes back is off until you turn it on in Settings.
- Tasks deleted in TickTick disappear from the phone. Many deletions at once need your approval first.
- Notion pages arrive under Notes in Remember, in the folder `Notion`.

**Where things are:** the first page shows how the last sync went and what waits for your approval. Accounts, *Choose what to sync*, where new Notion notes go and the background sync are in Settings (swipe down from the top of the screen).

Built, but not separately confirmed on the phone yet:

- New tasks written into a `TickTick: <list>` folder in Remember
- Due dates and tags edited on the phone
- Notes edited on the phone changing the Notion page
- Apple Reminders and Notes arriving from iCloud (nothing that exists in iCloud is changed)
- Choosing which lists, pages and folders come to the phone, and whether new ones come by themselves
- New notes for Notion and iCloud, written into the note folders `Notion` and `iCloud Notes` in Remember

## Setup

1. Download the `.bar` from the latest successful [remembersync-bar run](https://github.com/akosjuhaszme/syncberry/actions/workflows/remembersync.yml) (artifact `remembersync-dev-bar`, a GitHub login is needed) and sideload it to the rooted phone.
2. In TickTick on the web, create a personal API token (Settings > Account > API Token).
3. Open SyncBerry, enter the token and start a sync. The token is stored on the phone.

For Notion (optional, also works without TickTick):

1. At [app.notion.com/developers](https://app.notion.com/developers), under Personal access tokens, create a [new token](https://developers.notion.com/guides/get-started/personal-access-tokens) (free plans too, by the workspace owner). It covers all your pages, new ones too, and expires after a year at most. Allow it to read content, to update content if notes edited on the phone should change the page in Notion, and to insert content if new notes should go there.
2. Or, if only some pages should ever be visible to the app, create an internal connection at [app.notion.com/developers/connections](https://app.notion.com/developers/connections) instead and share those pages with it: in its Content access tab, or in the page's ••• menu under Connections. Subpages are included.
3. Enter the token in SyncBerry and start a sync.

For Apple Reminders and Notes (optional, also works alone):

1. Enter your Apple Account and its normal password in SyncBerry, then the six-digit code your Apple device shows (tap **Finish sign-in**). Keep the app open until then. No server is involved: the phone talks to Apple directly.
2. The password is not stored. Apple ends the session from time to time, then you sign in again.

Apple offers no official interface for this. SyncBerry uses the web services behind icloud.com, so a change at Apple can break it at any time. It does not work with Advanced Data Protection.

Try it with a few unimportant tasks first, because this is an alpha that can change and delete tasks in your TickTick account and change pages in Notion.

## More

- [app/README.md](app/README.md): how the sync behaves in detail
- [FEASIBILITY.md](FEASIBILITY.md): the original research (Hungarian)
- `spike/`: the small test app that first tried out the Remember API

SyncBerry is an independent project and is not affiliated with TickTick, Notion, Apple or BlackBerry. If you like it, you can [buy me a coffee on Ko-fi](https://ko-fi.com/akosjuhaszme).

## License

[MIT](LICENSE). How iCloud's web services work was learned from [pyicloud](https://github.com/timlaing/pyicloud) (MIT). Bundled: Mbed TLS (Apache-2.0) and the Mozilla root certificate list (MPL-2.0).

## Feedback

Swipe down from the top > *About* > *Bug report / feedback* is a short form that opens the phone's mail composer with your text and the app and phone version filled in. The app's log goes in only if you tick it, with names and links hidden, and nothing is sent until you press Send. You can also use the [form on GitHub](https://github.com/akosjuhaszme/syncberry/issues/new/choose).
