// SPDX-License-Identifier: AGPL-3.0-or-later
// Recorded ACP dialogue with a real MCP subprocess. No external service.
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>

#include <iostream>
#include <string>

namespace {
QJsonObject readLine() {
    std::string line;
    std::getline(std::cin, line);
    return QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
}
bool call(QProcess& relay, const QByteArray& request) {
    relay.write(request + '\n');
    while (!relay.canReadLine()) {
        if (!relay.waitForReadyRead(5000)) {
            return false;
        }
    }
    auto result = QJsonDocument::fromJson(relay.readLine()).object().value("result");
    return result.isObject() && !result.toObject().value("isError").toBool();
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--exit")) ||
        readLine().value("method").toString() != "initialize") {
        return 1;
    }
    std::cout << R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1}})" << std::endl;
    const auto params = readLine().value("params").toObject();
    auto server = params.value("mcpServers").toArray().at(0).toObject();
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto& entry : server.value("env").toArray()) {
        auto pair = entry.toObject();
        env.insert(pair.value("name").toString(), pair.value("value").toString());
    }
    QProcess relay;
    relay.setProcessEnvironment(env);
    QStringList args;
    for (const auto& argument : server.value("args").toArray()) {
        args << argument.toString();
    }
    relay.start(server.value("command").toString(), args);
    if (!relay.waitForStarted(5000) ||
        !call(
            relay,
            R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{}}})")) {
        return 2;
    }
    relay.write(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"
                "\n");
    std::cout << R"({"jsonrpc":"2.0","id":2,"result":{"sessionId":"recorded"}})" << std::endl;
    if (readLine().value("method").toString() != "session/prompt") {
        return 3;
    }
    std::cout
        << R"({"jsonrpc":"2.0","id":7,"method":"session/request_permission","params":{"sessionId":"recorded","toolCall":{"title":"External command","name":"command"},"options":[{"optionId":"y","kind":"allow_once"},{"optionId":"n","kind":"reject_once"}]}})"
        << std::endl;
    if (app.arguments().contains(QStringLiteral("--stall"))) {
        std::string ignored;
        while (std::getline(std::cin, ignored)) {
        }
        return 0;
    }
    if (readLine()
            .value("result")
            .toObject()
            .value("outcome")
            .toObject()
            .value("optionId")
            .toString() != "n") {
        return 4;
    }
    if (!call(relay,
              R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"context"}})")) {
        return 5;
    }
    std::cout
        << R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"recorded","update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"score read"}}}})"
        << std::endl;
    std::cout << R"({"jsonrpc":"2.0","id":3,"result":{"stopReason":"end_turn"}})" << std::endl;
    if (readLine().value("method").toString() != "session/set_config_option") {
        return 6;
    }
    std::cout << R"({"jsonrpc":"2.0","id":4,"result":{"configOptions":[]}})" << std::endl;
    if (readLine().value("method").toString() != "session/prompt") {
        return 7;
    }
    std::cout << R"({"jsonrpc":"2.0","id":5,"result":{"stopReason":"end_turn"}})" << std::endl;
    (void)readLine();
    return 0;
}
