#include "http_api.h"
#include "core.h"
#include <QHostAddress>
#include <QJsonDocument>
#include <QPointer>
#include <QTcpSocket>

namespace {
void respond(QTcpSocket *s, int status, const QByteArray &type, const QByteArray &body) {
    const QByteArray reason = status == 200 ? "OK" : status == 404 ? "Not Found" : "Bad Request";
    s->write("HTTP/1.1 " + QByteArray::number(status) + " " + reason + "\r\nContent-Type: " + type +
             "\r\nCache-Control: no-store\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    s->disconnectFromHost();
}
void json(QTcpSocket *s, const QJsonObject &o, int status = 200) { respond(s, status, "application/json", QJsonDocument(o).toJson(QJsonDocument::Compact)); }
}

HttpApi::HttpApi(Core *core, quint16 port, QObject *parent) : QObject(parent), m_core(core) {
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *s = m_server.nextPendingConnection()) {
            connect(s, &QTcpSocket::readyRead, this, [this, s] { serve(s); });
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        }
    });
    m_server.listen(QHostAddress::LocalHost, port);   // this PC only
}

void HttpApi::serve(QTcpSocket *s) {
    // Wait for the whole request: the headers, then Content-Length bytes of body.
    QByteArray buf = s->property("buf").toByteArray() + s->readAll();
    const int headEnd = int(buf.indexOf("\r\n\r\n"));
    if (headEnd < 0) { s->setProperty("buf", buf); return; }
    const QList<QByteArray> head = buf.left(headEnd).split('\n');
    qsizetype length = 0;
    for (const QByteArray &h : head) {
        const QByteArray l = h.trimmed().toLower();
        if (l.startsWith("content-length:")) length = l.mid(15).trimmed().toLongLong();
    }
    if (buf.size() < headEnd + 4 + length) { s->setProperty("buf", buf); return; }
    s->setProperty("buf", QByteArray());
    const QList<QByteArray> request = head.value(0).trimmed().split(' ');
    if (request.value(0) != "POST" || request.value(1) != "/call") { respond(s, 404, "text/plain", "not here"); return; }
    const QJsonObject req = QJsonDocument::fromJson(buf.mid(headEnd + 4, length)).object();
    QPointer<QTcpSocket> sock(s);
    m_core->call(req["method"].toString(), req["params"].toObject(), [sock](const QJsonObject &r, const QString &e) {
        if (!sock) return;
        if (e.isEmpty()) json(sock, {{"ok", true}, {"result", r}});
        else json(sock, {{"ok", false}, {"error", e}});
    });
}
