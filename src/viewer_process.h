#pragma once
// Starting the film viewer out of the way (minimised, not taking the focus) for indexing, and bringing it up when the
// player wants to watch. Windows only; elsewhere these do nothing but start it.
#include <QString>
#include <QStringList>

namespace ViewerProcess {
// The usual places Aces High is installed (every drive C to H): the AI-socket test viewer first, then the release.
QStringList find();
// Start it minimised; false if it couldn't be started.
bool startMinimised(const QString &exePath);
// Is a viewer with this exe's file name running?
bool running(const QString &exePath);
// Is Aces High itself running? The viewer won't start beside it.
bool gameRunning();
// Minimise or restore and bring to the front every window of the running viewer(s) with this exe's file name.
void minimise(const QString &exePath);
void show(const QString &exePath);
// WORKAROUND (remove when the viewer can open a film without asking): while indexing, answer the
// viewer's question box: yes = download the terrain (the player said so), else the way that changes nothing - No (don't download a terrain), or OK when No isn't offered
// ("not on the download server"). Returns "<question> -> <button>", or empty if no box is up.
QString answerQuestion(const QString &exePath, bool yes);
// End every running viewer with this exe's file name at once (after `quit` on its socket was given time and didn't).
void stop(const QString &exePath);
}
