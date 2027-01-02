<img src="assets/app_icon.png" width="150" align="right" alt="AH Film Database">

# AH Film Database

**Find any fight in your Aces High films. Watch it again, or make a film of it.**

You have a folder full of films and no idea which one has that three-kill Hurricane sortie. AH Film Database (AHDB) looks
through every film once. After that you can search them by aircraft, pilot, map, date or number of kills, and Play opens
the film in Aces High's own film viewer (AHFilm), ten seconds before it happened. Sit back and watch, or start filming.

![The Films list: each film with its date, map, aircraft, and a strip of your kills and deaths](help/films.png)

> **[Download AHDB](../../releases/latest)**, free, for Windows. It needs Aces High III 3.08 Patch 2 or later. Then see
> [Getting started](#getting-started).

**Thank you, HiTech.** AHDB exists because HiTech Creations added what it needed to the game and its film viewer. The viewer
can now tell AHDB when and where a film was recorded and who was in it. Since 3.08 Patch 2, films also record which arena they
were made in and whether kill messages were on, which is how AHDB can tell an FSO film from a normal night.

## What you can find

**Your sorties.** One row for each flight, even when an evening's recording holds ten of them: what you flew, who you shot
down, your assists and how it ended. Type another pilot's name to see theirs.

![My sorties, with hurricane typed under Aircraft](help/sorties.png)

**Your films.** When and where each was recorded, what you flew, and a strip that shows where the action is (see
[below](#reading-the-kill-strips)). Find films by map, aircraft, squad or who was in them.

**What happened in a film.** Your kills, deaths and landings, the fights near you, and everyone who was in it. Click a mark
on the strip to play that moment.

![One film's page, with a wide strip of kills and deaths across the top](help/film.png)

**Your hardest shots.** Each of your kills gets a number for how hard the shot was: how far ahead you had to aim, the range,
how fast the target was crossing and how hard you were turning.

![My hardest shots: each kill with its difficulty, range, crossing speed and g](help/shots.png)

**Crashes, collisions, assists and more.** Under **Moments**, pick your assists, your crashes and bailouts, your collisions (with
who it was, wherever the film says) or the bases captured, in every film at once.

**Anything said or done.** Landings, chat, host messages, bombs and rockets, in every film at once.

## Making films

The slow part of making a film is finding the shots. AHDB does that part, and AHFilm is where you make the film:

1. **Find your material.** Your hardest shots, your best sorties, every kill in a Spitfire, or the night someone said
   something funny in chat.
2. **Press Play.** AHFilm opens that film, just before the moment.
3. **Make your film there.** AHDB lets go of AHFilm as soon as it's playing, so it's all yours: cut the clip, set up your
   cameras and make the video.

For camera controls with sliders and a map, see the
[Aces High film companion](https://github.com/steelington/aces-high-film-companion). It works with AHFilm too.

## Reading the kill strips

Every film has a small chart of itself, from its first second on the left to its last on the right. One look tells you
whether it was a busy night and where to start watching.

![How to read a strip: green up for a kill, taller for several close together, red down for being shot down, and an FSO film before and after matching](help/strips.png)

- **Green, up:** you shot someone down. Several kills close together make one taller mark.
- **Red, down:** you were shot down.
- **Faint:** your kills in this film aren't known yet. It is, or may be, a special event (next section).

On a film's own page the strip is bigger, and also shows your assists (short, pale green, up), your crashes and bailouts
(orange, down) and your collisions (a yellow square on the line). Rest the mouse on a mark to see who it was, and click it to play that moment.

## FSO and other special events

In FSO, scenarios and other special events the game hides who shot whom, so those films can't show your kills on their own.
AHDB gets them from the public logs on **[aceshigh.events](https://aceshigh.events)**.

**AHDB matches your films to their events by itself**, old ones too. It does that when you add films and each time it starts,
as soon as the event's log is there. If you have years of event films, the first time takes a few minutes. If
AHDB isn't sure about one, it leaves it for you, and clips are always yours to match:

1. On the **Films** tab, press **Match event...** beside the film.
2. Check the dates and press **Look**. AHDB looks up the events flown around then, most likely first: press **This one** on
   yours.
3. It downloads that event's log, lines it up with your film, and fills in every kill with who shot whom.

**Just flown it?** An event's log can take a while to reach aceshigh.events. If yours isn't listed, close the window and press
**Look** again later. AHDB checks for new logs each time. Not every event's log is added to aceshigh.events. If yours doesn't
appear after a few days, ask the CM who ran it.

Now the film has its strip and its timeline, and your FSO kills turn up in your sorties and searches like any others. AHDB
only reads the site: your films and names aren't sent.

### If you have FSOStats

[FSOStats](https://github.com/steelington/FSOStats) already keeps every FSO log on your PC, so AHDB can use those and only
download the new ones. If FSOStats is installed, AHDB finds its database by itself. To check, or if yours is somewhere else:

1. Press **Options**.
2. Press **Connect...** and choose `fsostats.db`. The installed FSOStats app keeps it in `%LOCALAPPDATA%\FSOStats`.

![The Options window: the FSOStats database is connected, with the number of FSO logs in it and the date of the latest](help/options.png)

AHDB only reads that file and never changes it. **Disconnect** goes back to downloading every log. Keep FSOStats up to
date: before version 0.2.1 its Update button saved no new logs.

## Getting started

You need Windows and Aces High III.

1. Download the zip from **[Releases](../../releases/latest)** and unzip it anywhere. There's nothing to install.
2. Close Aces High and run `AHDB.exe`. Windows may warn you the first time, because the program isn't code-signed: press
   **More info**, then **Run anyway**.
3. Follow the three steps on the first page: your films folder, your pilot name, **Add my films**.

![The setup page: a films folder, a pilot name, and the Add my films button](help/setup.png)

**Years of films?** You don't have to add them all at once. Under step 3, **Which ones?** adds only the last few months, the
last year or two, or the films between two dates. The newest are always added first. Add the rest whenever you like: choose
**All my films** and add again.

**Films in more than one place?** Press **Add another folder...** for each: other drives and network drives work too, and
folders inside them are included.

Adding takes about 4 seconds a film. Measuring your shots comes after that, a few seconds for each kill. You can stop at any
time and carry on later. When you have recorded more films, press **Add new films** and only the new ones are read.

**[The manual](docs/MANUAL.md)** covers everything else, including what to do when something goes wrong. It's also in the
program: press **Help** or F1.

## Your films are safe

- AHDB never changes, moves or deletes a film. The game's own film viewer reads them.
- Everything stays on your PC. AHDB goes online for two things only: when it starts, it asks GitHub whether there is
  a newer version, and for films of special events, it fetches the public lists and logs from aceshigh.events. Your films
  and names are never sent.
- If there is a newer version, an **Update available** button opens the download page. AHDB never downloads or installs anything by
  itself.
- If you agree to update your maps, the film viewer downloads them from HiTech Creations.

## Ask your AI (optional)

If you use Claude, or another AI program that supports MCP, it can search your films for you: *"About three months ago I got
a few kills in a Hurricane. Find that film and play it."* It can do everything the window can.

Claude Desktop (Settings > Developer > Edit Config):

    { "mcpServers": { "ahdb": { "command": "C:\\path\\to\\AHDB\\ahdb-mcp.exe" } } }

Claude Code:

    claude mcp add ahdb -- "C:\path\to\AHDB\ahdb-mcp.exe"

If your AI gets lost, give it [this guide](help/FOR_YOUR_AI.md). What it looks up in your library is sent to the company that
runs it, like anything else you share with it.

## Something wrong, or an idea?

Open an [issue](../../issues). Say what you pressed, what you expected and what you saw. Please don't attach a film unless
you're happy for everyone to see it: films hold other players' chat.

## Building it yourself

Qt 6.5 or later (Sql, Concurrent, Quick), CMake and Visual Studio:

    cmake -S . -B build -DCMAKE_PREFIX_PATH=<Qt>/msvc2022_64
    cmake --build build --config Release

It talks to the film viewer only through the viewer's own command socket, and never reads inside a film file. The window
can be tested without a viewer: see the first lines of `tools/window_test.qml` and `tools/film_line_test.py`.

## Licence

MIT: see [LICENSE](LICENSE). Aces High is HiTech Creations' game; this is a player's project, not theirs.
