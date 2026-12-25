#pragma once
// The app's private door for its MCP server (ahdb-mcp.exe) and other local tools: a named pipe that only this Windows
// user can open (no network port). One JSON object a line each way: {"method": ..., "params": {...}} in,
// {"ok": true, "result": {...}} or {"ok": false, "error": "..."} out, in order.
#include <QLocalServer>
#include <QObject>

class Core;

class LocalApi : public QObject {
    Q_OBJECT
public:
    static QString defaultName();   // "AHDB-api"
    LocalApi(Core *core, const QString &name, QObject *parent = nullptr);
    bool listening() const { return m_server.isListening(); }
private:
    Core *m_core;
    QLocalServer m_server;
};
