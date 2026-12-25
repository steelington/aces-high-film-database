// Is there a newer AHDB? One anonymous request to GitHub when the program starts: its User-Agent names AHDB and its version,
// and nothing else is sent. A newer release shows a button that opens its page in the browser; AHDB downloads and installs
// nothing. Anything that goes wrong (offline, GitHub down, an odd version number) means no button, and no message about it.
#include "core.h"
#include <QDesktopServices>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QUrl>
#include <QVersionNumber>

static const QString Releases = QStringLiteral("https://github.com/steelington/aces-high-film-database/releases");

QString Core::newerVersion(const QString &tag, const QString &current) {
    int at = 0; while (at < tag.size() && !tag[at].isDigit()) ++at;       // "v0.4.0", "AHDB 0.4"
    const QVersionNumber offered = QVersionNumber::fromString(tag.mid(at)), mine = QVersionNumber::fromString(current);
    if (offered.isNull() || mine.isNull() || QVersionNumber::compare(offered.normalized(), mine.normalized()) <= 0) return {};   // 0.3 is 0.3.0
    return offered.toString();
}

void Core::checkForUpdate() {
    const QString test = qEnvironmentVariable("AHDB_UPDATE_API");          // tools/update_test.py's stand-in
    QNetworkRequest rq(QUrl(test.isEmpty() ? QStringLiteral("https://api.github.com/repos/steelington/aces-high-film-database/releases/latest") : test));
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AHDB/" AHDB_VERSION));
    rq.setRawHeader("Accept", "application/vnd.github+json");
    rq.setRawHeader("Accept-Language", "en");      // Qt would send the PC's own
    rq.setTransferTimeout(6000);
    QNetworkReply *r = m_net.get(rq);
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) return;
        const QString version = newerVersion(QJsonDocument::fromJson(r->readAll()).object()["tag_name"].toString(), AHDB_VERSION);
        if (version.isEmpty()) return;
        m_update = version; emit changed();
    });
}

bool Core::openUpdate() { return QDesktopServices::openUrl(QUrl(Releases + "/latest")); }
