#include "viewer_process.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace ViewerProcess {

// The viewer is going 64-bit (the ah64 folder, as in the public beta); ah32 is the 32-bit one. Both are looked for,
// 64-bit first, and within each the AI-socket test viewer (ahfilmai.exe) before the release name.
QStringList find() {
    QStringList found;
    const QStringList installs{"Program Files (x86)/HiTech Creations/Aces High III", "Program Files/HiTech Creations/Aces High III",
                               "HiTech Creations/Aces High III", "Games/Aces High III", "Games/AHIII/Aces High III", "Aces High III",
                               "Program Files (x86)/HiTech Creations/Aces High Beta", "Program Files/HiTech Creations/Aces High Beta",
                               "Aces High Beta"};
    const QStringList bits{"ah64", "ah32"}, exes{"ahfilmai.exe", "ahfilm.exe"};
    auto add = [&](const QString &install) {
        for (const QString &b : bits) for (const QString &e : exes) {
            const QString n = QDir::toNativeSeparators(install + "/" + b + "/" + e);
            if (QFileInfo::exists(n) && !found.contains(n)) found << n;
        }
    };
    for (char d = 'C'; d <= 'H'; ++d) for (const QString &i : installs) add(QString("%1:/%2").arg(d).arg(i));
    // Deeper: <drive>:\Games\<anything>\<install> and <drive>:\<anything>\<install>, where install is Aces High III or
    // Aces High Beta (the beta's installer nests a second "Aces High Beta" folder).
    for (char d = 'C'; d <= 'H'; ++d)
        for (const QString &root : {QString("%1:/Games").arg(d), QString("%1:/").arg(d)})
            for (const QString &sub : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                for (const QString &i : {"Aces High III", "Aces High Beta", "Aces High Beta/Aces High Beta"})
                    add(QDir(root).filePath(sub + "/" + i));
    QStringList sorted;
    for (const QString &b : bits) for (const QString &e : exes)
        for (const QString &p : found) if (p.contains("\\" + b + "\\", Qt::CaseInsensitive) && p.endsWith(e, Qt::CaseInsensitive) && !sorted.contains(p)) sorted << p;
    return sorted;
}

#ifdef Q_OS_WIN
static QSet<DWORD> pidsOf(const QString &exePath) {
    QSet<DWORD> pids;
    const std::wstring name = QFileInfo(exePath).fileName().toStdWString();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (_wcsicmp(pe.szExeFile, name.c_str()) == 0) pids.insert(pe.th32ProcessID);
    CloseHandle(snap);
    return pids;
}

struct Find { QSet<DWORD> pids; QList<HWND> windows; };
static BOOL CALLBACK collect(HWND w, LPARAM l) {
    auto *f = reinterpret_cast<Find *>(l);
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (f->pids.contains(pid) && IsWindowVisible(w) && GetWindow(w, GW_OWNER) == nullptr) f->windows << w;
    return TRUE;
}
static QList<HWND> windowsOf(const QString &exePath) {
    Find f{pidsOf(exePath), {}};
    if (!f.pids.isEmpty()) EnumWindows(collect, reinterpret_cast<LPARAM>(&f));
    return f.windows;
}
#endif

#ifdef Q_OS_WIN
static QString textOf(HWND h) { wchar_t b[1024]; const int n = GetWindowTextW(h, b, 1024); return QString::fromWCharArray(b, n); }
static QString classOf(HWND h) { wchar_t b[64]; const int n = GetClassNameW(h, b, 64); return QString::fromWCharArray(b, n); }
struct Boxes { QSet<DWORD> pids; QList<HWND> boxes; };
static BOOL CALLBACK collectBoxes(HWND w, LPARAM l) {
    auto *f = reinterpret_cast<Boxes *>(l);
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (f->pids.contains(pid) && IsWindowVisible(w) && classOf(w) == "#32770") f->boxes << w;   // a message box
    return TRUE;
}
static BOOL CALLBACK collectKids(HWND w, LPARAM l) { reinterpret_cast<QList<HWND> *>(l)->append(w); return TRUE; }
#endif

QString answerQuestion(const QString &exePath, bool yes) {
#ifdef Q_OS_WIN
    Boxes f{pidsOf(exePath), {}};
    if (f.pids.isEmpty()) return {};
    EnumWindows(collectBoxes, reinterpret_cast<LPARAM>(&f));
    for (HWND box : f.boxes) {
        QList<HWND> kids;
        EnumChildWindows(box, collectKids, reinterpret_cast<LPARAM>(&kids));
        QString question;
        for (HWND k : kids) if (classOf(k) == "Static") question += textOf(k).simplified() + " ";
        question = question.trimmed();
        if (question.isEmpty()) continue;   // still being built: its text isn't there yet, so look again next time
        for (const QString &want : {yes ? QStringLiteral("yes") : QStringLiteral("no"), QStringLiteral("ok")})
            for (HWND k : kids) {
                const QString label = textOf(k).remove('&').trimmed();   // read before the click closes the box
                if (classOf(k) == "Button" && label.compare(want, Qt::CaseInsensitive) == 0) {
                    SendMessageW(k, BM_CLICK, 0, 0);
                    return textOf(box) + ": " + question + " -> " + label;
                }
            }
    }
#else
    Q_UNUSED(exePath); Q_UNUSED(yes);
#endif
    return {};
}

bool startMinimised(const QString &exePath) {
    QProcess p;
    p.setProgram(exePath);
    p.setWorkingDirectory(QFileInfo(exePath).absolutePath());
#ifdef Q_OS_WIN
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        a->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
        a->startupInfo->wShowWindow = SW_SHOWMINNOACTIVE;
    });
#endif
    return p.startDetached();
}

bool running(const QString &exePath) {
#ifdef Q_OS_WIN
    return !pidsOf(exePath).isEmpty();
#else
    Q_UNUSED(exePath); return false;
#endif
}

bool gameRunning() { return running("aceshigh11.exe") || running("aceshigh.exe"); }

void minimise(const QString &exePath) {
#ifdef Q_OS_WIN
    for (HWND w : windowsOf(exePath)) if (!IsIconic(w)) ShowWindow(w, SW_SHOWMINNOACTIVE);
#else
    Q_UNUSED(exePath);
#endif
}

void show(const QString &exePath) {
#ifdef Q_OS_WIN
    for (HWND w : windowsOf(exePath)) {
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
    }
#else
    Q_UNUSED(exePath);
#endif
}

void stop(const QString &exePath) {
#ifdef Q_OS_WIN
    for (DWORD pid : pidsOf(exePath))
        if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) { TerminateProcess(h, 1); CloseHandle(h); }
#else
    Q_UNUSED(exePath);
#endif
}

}
