#pragma once
// A local API for tests and automation (started with --api): POST /call {"method": ..., "params": {...}} ->
// {"ok": true, "result": ...} or {"ok": false, "error": ...}. Listens on 127.0.0.1 only: nothing else on the network
// can reach it.
#include <QObject>
#include <QTcpServer>

class Core;

class HttpApi : public QObject {
    Q_OBJECT
public:
    HttpApi(Core *core, quint16 port, QObject *parent = nullptr);
    bool listening() const { return m_server.isListening(); }

private:
    void serve(QTcpSocket *s);
    Core *m_core;
    QTcpServer m_server;
};
