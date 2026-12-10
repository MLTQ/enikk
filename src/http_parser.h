#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QtGlobal>

struct ParsedExchange {
    QString id;
    qint64 timestampMs = 0;
    qint64 ttftMs = -1;
    qint64 durationMs = 0;
    qint64 srcPid = 0;
    qint64 dstPid = 0;
    QString srcName;
    QString dstName;
    quint16 srcPort = 0;
    quint16 dstPort = 0;
    QString source = QStringLiteral("tap"); // tap, proxy, sdk
    QString method;
    QString path;
    int statusCode = 0;
    bool streaming = false;
    bool completed = false;
    QString protocolKind = QStringLiteral("http"); // openai, anthropic, ollama, comfyui, tts, http
    QString model;
    QString systemPrompt;
    QString promptText;
    QString thinkingText;
    QString responseText;
    QString rawRequest;
    QString rawResponse;
    int promptTokens = 0;
    int completionTokens = 0;
    quint64 requestBytes = 0;
    quint64 responseBytes = 0;
};

// Parses HTTP/1.1 requests, responses, chunked transfer encoding, and SSE
// token streams across OpenAI, llama.cpp, vLLM, Anthropic, Ollama, ComfyUI,
// and TTS endpoints to extract human-readable prompts and responses.
class HttpParser {
public:
    static bool looksLikeHttpRequest(const QByteArray &data);
    static bool looksLikeHttpResponse(const QByteArray &data);

    static QByteArray decodeChunked(const QByteArray &body);
    static QHash<QString, QString> parseHeaders(const QByteArray &headerBlock);

    static bool parseRequest(const QByteArray &raw, ParsedExchange &out);
    static bool parseResponse(const QByteArray &raw, ParsedExchange &out);

    static void splitThinkTags(const QString &input, QString &thinkingOut, QString &answerOut);
    static QString formatBytes(quint64 bytes);
};
