#include "http_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace {

constexpr int kMaxRawPreviewBytes = 65536;

bool isBinaryContentType(const QString &contentType) {
    const QString ct = contentType.toLower();
    return ct.startsWith(QLatin1String("audio/"))
        || ct.startsWith(QLatin1String("image/"))
        || ct.startsWith(QLatin1String("video/"))
        || ct.startsWith(QLatin1String("application/octet-stream"))
        || ct.startsWith(QLatin1String("application/pdf"));
}

QString extractMessageContent(const QJsonValue &contentVal) {
    if (contentVal.isString())
        return contentVal.toString();
    if (contentVal.isArray()) {
        QStringList parts;
        for (const QJsonValue &item : contentVal.toArray()) {
            if (item.isString()) {
                parts.append(item.toString());
            } else if (item.isObject()) {
                const QJsonObject obj = item.toObject();
                const QString type = obj.value(QLatin1String("type")).toString();
                if (type == QLatin1String("text") || type == QLatin1String("input_text") || type == QLatin1String("output_text")) {
                    parts.append(obj.value(QLatin1String("text")).toString());
                } else if (type == QLatin1String("image_url") || type == QLatin1String("image")) {
                    parts.append(QStringLiteral("[image]"));
                } else if (type == QLatin1String("input_audio") || type == QLatin1String("audio")) {
                    parts.append(QStringLiteral("[audio]"));
                } else if (type == QLatin1String("tool_use") || type == QLatin1String("tool_call")) {
                    parts.append(QStringLiteral("[tool_call: %1]").arg(obj.value(QLatin1String("name")).toString()));
                } else if (type == QLatin1String("tool_result")) {
                    parts.append(QStringLiteral("[tool_result: %1]").arg(extractMessageContent(obj.value(QLatin1String("content"))).left(240)));
                } else if (obj.contains(QLatin1String("text"))) {
                    parts.append(obj.value(QLatin1String("text")).toString());
                }
            }
        }
        return parts.join(QLatin1String("\n"));
    }
    return {};
}

QString prettyTruncated(const QByteArray &data, int maxLen = kMaxRawPreviewBytes) {
    if (data.size() <= maxLen)
        return QString::fromUtf8(data);
    return QString::fromUtf8(data.left(maxLen))
        + QStringLiteral("\n… (%1 total)").arg(HttpParser::formatBytes(static_cast<quint64>(data.size())));
}

void parseComfyPrompt(const QJsonObject &root, ParsedExchange &out) {
    out.protocolKind = QStringLiteral("comfyui");
    const QJsonObject graph = root.value(QLatin1String("prompt")).isObject()
        ? root.value(QLatin1String("prompt")).toObject()
        : root;

    QStringList models;
    QStringList prompts;
    for (auto it = graph.begin(); it != graph.end(); ++it) {
        if (!it.value().isObject())
            continue;
        const QJsonObject node = it.value().toObject();
        const QString classType = node.value(QLatin1String("class_type")).toString();
        const QJsonObject inputs = node.value(QLatin1String("inputs")).toObject();

        for (const char *key : {"ckpt_name", "unet_name", "model_name", "diffusion_model", "lora_name"}) {
            const QString v = inputs.value(QLatin1String(key)).toString();
            if (!v.isEmpty() && !models.contains(v))
                models.append(v);
        }
        if (classType.contains(QLatin1String("CLIPTextEncode"), Qt::CaseInsensitive)
            || classType.contains(QLatin1String("Prompt"), Qt::CaseInsensitive)) {
            const QString text = inputs.value(QLatin1String("text")).toString().trimmed();
            if (!text.isEmpty())
                prompts.append(QStringLiteral("[%1] %2").arg(classType, text));
        }
    }
    if (!models.isEmpty())
        out.model = models.join(QLatin1String(", "));
    if (!prompts.isEmpty())
        out.promptText = prompts.join(QLatin1String("\n\n"));
}

void parseJsonRequest(const QByteArray &body, ParsedExchange &out) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        out.promptText = prettyTruncated(body, 4096);
        return;
    }

    const QJsonObject obj = doc.object();
    if (obj.contains(QLatin1String("model")) && obj.value(QLatin1String("model")).isString())
        out.model = obj.value(QLatin1String("model")).toString();
    if (obj.value(QLatin1String("stream")).toBool(false))
        out.streaming = true;

    const QString pathLower = out.path.toLower();

    // ComfyUI workflow submission.
    if (pathLower.startsWith(QLatin1String("/prompt")) && obj.value(QLatin1String("prompt")).isObject()) {
        parseComfyPrompt(obj, out);
        return;
    }

    // TTS endpoints (/v1/audio/speech, /tts, /speak).
    if (pathLower.contains(QLatin1String("audio/speech"))
        || pathLower.contains(QLatin1String("/tts"))
        || pathLower.contains(QLatin1String("/speak"))) {
        out.protocolKind = QStringLiteral("tts");
        const QString voice = obj.value(QLatin1String("voice")).toString();
        if (!voice.isEmpty())
            out.model = out.model.isEmpty() ? voice : (out.model + QStringLiteral(" · ") + voice);
        const QString text = obj.contains(QLatin1String("input"))
            ? obj.value(QLatin1String("input")).toString()
            : obj.value(QLatin1String("text")).toString();
        out.promptText = text;
        return;
    }

    // Anthropic Messages API.
    if (pathLower.contains(QLatin1String("/messages"))) {
        out.protocolKind = QStringLiteral("anthropic");
        if (obj.contains(QLatin1String("system")))
            out.systemPrompt = extractMessageContent(obj.value(QLatin1String("system")));
    } else if (pathLower.startsWith(QLatin1String("/api/chat")) || pathLower.startsWith(QLatin1String("/api/generate"))) {
        out.protocolKind = QStringLiteral("ollama");
    } else if (pathLower.contains(QLatin1String("/chat/completions"))
               || pathLower.contains(QLatin1String("/completions"))
               || pathLower.contains(QLatin1String("/completion"))
               || pathLower.contains(QLatin1String("/embeddings"))
               || obj.contains(QLatin1String("messages"))) {
        out.protocolKind = QStringLiteral("openai");
    }

    // Chat messages array (OpenAI, vLLM, llama.cpp, Anthropic, Ollama).
    if (obj.value(QLatin1String("messages")).isArray()) {
        QStringList sysParts;
        QStringList turns;
        const QJsonArray messages = obj.value(QLatin1String("messages")).toArray();
        for (const QJsonValue &mv : messages) {
            if (!mv.isObject())
                continue;
            const QJsonObject m = mv.toObject();
            const QString role = m.value(QLatin1String("role")).toString();
            const QString content = extractMessageContent(m.value(QLatin1String("content")));
            if (role == QLatin1String("system") || role == QLatin1String("developer")) {
                if (!content.isEmpty())
                    sysParts.append(content);
            } else {
                QString line;
                if (!content.isEmpty()) {
                    line = QStringLiteral("[%1] %2").arg(role.isEmpty() ? QStringLiteral("user") : role, content);
                } else if (m.value(QLatin1String("tool_calls")).isArray()) {
                    QStringList names;
                    for (const QJsonValue &tc : m.value(QLatin1String("tool_calls")).toArray())
                        names.append(tc.toObject().value(QLatin1String("function")).toObject().value(QLatin1String("name")).toString());
                    line = QStringLiteral("[%1] tool_calls: %2").arg(role, names.join(QLatin1String(", ")));
                }
                if (!line.isEmpty())
                    turns.append(line);
            }
        }
        if (!sysParts.isEmpty() && out.systemPrompt.isEmpty())
            out.systemPrompt = sysParts.join(QLatin1String("\n\n"));
        out.promptText = turns.join(QLatin1String("\n\n"));
        return;
    }

    // Single-prompt completion / embedding / generic RPC.
    for (const char *key : {"prompt", "input", "text", "query", "content"}) {
        if (obj.contains(QLatin1String(key))) {
            const QJsonValue v = obj.value(QLatin1String(key));
            if (v.isString()) {
                out.promptText = v.toString();
                return;
            }
            if (v.isArray()) {
                out.promptText = extractMessageContent(v);
                return;
            }
        }
    }

    out.promptText = prettyTruncated(doc.toJson(QJsonDocument::Indented), 4096);
}

void parseSseResponse(const QByteArray &body, ParsedExchange &out) {
    out.streaming = true;
    QString thinking;
    QString answer;
    const QList<QByteArray> lines = body.split('\n');
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (!line.startsWith("data:"))
            continue;
        QByteArray payload = line.mid(5).trimmed();
        if (payload.isEmpty() || payload == "[DONE]")
            continue;
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(payload, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject())
            continue;
        const QJsonObject obj = doc.object();

        if (out.model.isEmpty() && obj.value(QLatin1String("model")).isString())
            out.model = obj.value(QLatin1String("model")).toString();

        // Usage stats (OpenAI stream_options / llama.cpp timings).
        if (obj.value(QLatin1String("usage")).isObject()) {
            const QJsonObject u = obj.value(QLatin1String("usage")).toObject();
            if (u.contains(QLatin1String("prompt_tokens")))
                out.promptTokens = u.value(QLatin1String("prompt_tokens")).toInt();
            if (u.contains(QLatin1String("completion_tokens")))
                out.completionTokens = u.value(QLatin1String("completion_tokens")).toInt();
        }

        // OpenAI / vLLM / llama-server chat completion SSE deltas.
        if (obj.value(QLatin1String("choices")).isArray()) {
            const QJsonArray choices = obj.value(QLatin1String("choices")).toArray();
            if (!choices.isEmpty() && choices[0].isObject()) {
                const QJsonObject c0 = choices[0].toObject();
                const QJsonObject delta = c0.value(QLatin1String("delta")).toObject();
                if (!delta.isEmpty()) {
                    const QString rc = delta.value(QLatin1String("reasoning_content")).toString();
                    if (!rc.isEmpty())
                        thinking.append(rc);
                    const QString r = delta.value(QLatin1String("reasoning")).toString();
                    if (!r.isEmpty())
                        thinking.append(r);
                    const QString content = delta.value(QLatin1String("content")).toString();
                    if (!content.isEmpty())
                        answer.append(content);
                    if (delta.value(QLatin1String("tool_calls")).isArray()) {
                        for (const QJsonValue &tc : delta.value(QLatin1String("tool_calls")).toArray()) {
                            const QJsonObject fn = tc.toObject().value(QLatin1String("function")).toObject();
                            const QString name = fn.value(QLatin1String("name")).toString();
                            const QString args = fn.value(QLatin1String("arguments")).toString();
                            if (!name.isEmpty())
                                answer.append(QStringLiteral("\n[tool_call: %1] ").arg(name));
                            if (!args.isEmpty())
                                answer.append(args);
                        }
                    }
                } else if (c0.value(QLatin1String("text")).isString()) {
                    answer.append(c0.value(QLatin1String("text")).toString());
                }
            }
            continue;
        }

        // Anthropic SSE content_block_delta.
        if (obj.value(QLatin1String("type")).toString() == QLatin1String("content_block_delta")) {
            const QJsonObject delta = obj.value(QLatin1String("delta")).toObject();
            const QString dt = delta.value(QLatin1String("type")).toString();
            if (dt == QLatin1String("thinking_delta"))
                thinking.append(delta.value(QLatin1String("thinking")).toString());
            else if (dt == QLatin1String("text_delta"))
                answer.append(delta.value(QLatin1String("text")).toString());
            continue;
        }

        // llama.cpp native /completion SSE format.
        if (obj.value(QLatin1String("content")).isString()) {
            answer.append(obj.value(QLatin1String("content")).toString());
        }
    }

    if (thinking.isEmpty() && answer.contains(QLatin1String("<think>"))) {
        QString parsedThink, parsedAnswer;
        HttpParser::splitThinkTags(answer, parsedThink, parsedAnswer);
        out.thinkingText = parsedThink;
        out.responseText = parsedAnswer;
    } else {
        out.thinkingText = thinking;
        out.responseText = answer;
    }
}

void parseJsonOrNdjsonResponse(const QByteArray &body, ParsedExchange &out) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error == QJsonParseError::NoError && doc.isObject()) {
        const QJsonObject obj = doc.object();
        if (out.model.isEmpty() && obj.value(QLatin1String("model")).isString())
            out.model = obj.value(QLatin1String("model")).toString();

        if (obj.value(QLatin1String("usage")).isObject()) {
            const QJsonObject u = obj.value(QLatin1String("usage")).toObject();
            out.promptTokens = u.value(QLatin1String("prompt_tokens")).toInt(u.value(QLatin1String("input_tokens")).toInt());
            out.completionTokens = u.value(QLatin1String("completion_tokens")).toInt(u.value(QLatin1String("output_tokens")).toInt());
        }

        // OpenAI / vLLM / llama.cpp chat or text completion.
        if (obj.value(QLatin1String("choices")).isArray()) {
            const QJsonArray choices = obj.value(QLatin1String("choices")).toArray();
            if (!choices.isEmpty() && choices[0].isObject()) {
                const QJsonObject c0 = choices[0].toObject();
                if (c0.value(QLatin1String("message")).isObject()) {
                    const QJsonObject msg = c0.value(QLatin1String("message")).toObject();
                    QString think = msg.value(QLatin1String("reasoning_content")).toString();
                    if (think.isEmpty())
                        think = msg.value(QLatin1String("reasoning")).toString();
                    QString ans = extractMessageContent(msg.value(QLatin1String("content")));
                    if (msg.value(QLatin1String("tool_calls")).isArray()) {
                        for (const QJsonValue &tc : msg.value(QLatin1String("tool_calls")).toArray()) {
                            const QJsonObject fn = tc.toObject().value(QLatin1String("function")).toObject();
                            ans.append(QStringLiteral("\n[tool_call: %1(%2)]")
                                           .arg(fn.value(QLatin1String("name")).toString(),
                                                fn.value(QLatin1String("arguments")).toString()));
                        }
                    }
                    if (think.isEmpty() && ans.contains(QLatin1String("<think>"))) {
                        HttpParser::splitThinkTags(ans, out.thinkingText, out.responseText);
                    } else {
                        out.thinkingText = think;
                        out.responseText = ans;
                    }
                    return;
                }
                if (c0.value(QLatin1String("text")).isString()) {
                    HttpParser::splitThinkTags(c0.value(QLatin1String("text")).toString(), out.thinkingText, out.responseText);
                    return;
                }
            }
        }

        // Anthropic Messages response.
        if (obj.value(QLatin1String("content")).isArray()) {
            QStringList thinkParts, textParts;
            for (const QJsonValue &block : obj.value(QLatin1String("content")).toArray()) {
                const QJsonObject b = block.toObject();
                const QString bt = b.value(QLatin1String("type")).toString();
                if (bt == QLatin1String("thinking"))
                    thinkParts.append(b.value(QLatin1String("thinking")).toString());
                else if (bt == QLatin1String("text"))
                    textParts.append(b.value(QLatin1String("text")).toString());
                else if (bt == QLatin1String("tool_use"))
                    textParts.append(QStringLiteral("[tool_use: %1]").arg(b.value(QLatin1String("name")).toString()));
            }
            out.thinkingText = thinkParts.join(QLatin1String("\n\n"));
            out.responseText = textParts.join(QLatin1String("\n\n"));
            return;
        }

        // Ollama non-streaming or llama.cpp /completion.
        if (obj.value(QLatin1String("message")).isObject()) {
            const QString ans = obj.value(QLatin1String("message")).toObject().value(QLatin1String("content")).toString();
            HttpParser::splitThinkTags(ans, out.thinkingText, out.responseText);
            return;
        }
        if (obj.value(QLatin1String("response")).isString()) {
            HttpParser::splitThinkTags(obj.value(QLatin1String("response")).toString(), out.thinkingText, out.responseText);
            return;
        }
        if (obj.value(QLatin1String("content")).isString()) {
            HttpParser::splitThinkTags(obj.value(QLatin1String("content")).toString(), out.thinkingText, out.responseText);
            return;
        }

        out.responseText = prettyTruncated(doc.toJson(QJsonDocument::Indented), 4096);
        return;
    }

    // Try Ollama NDJSON streaming format.
    QString ndAnswer;
    bool matchedNd = false;
    for (QByteArray line : body.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty() || !line.startsWith('{'))
            continue;
        QJsonParseError lerr{};
        const QJsonDocument ldoc = QJsonDocument::fromJson(line, &lerr);
        if (lerr.error != QJsonParseError::NoError || !ldoc.isObject())
            continue;
        const QJsonObject lo = ldoc.object();
        if (lo.value(QLatin1String("response")).isString()) {
            ndAnswer.append(lo.value(QLatin1String("response")).toString());
            matchedNd = true;
        } else if (lo.value(QLatin1String("message")).isObject()) {
            ndAnswer.append(lo.value(QLatin1String("message")).toObject().value(QLatin1String("content")).toString());
            matchedNd = true;
        }
    }
    if (matchedNd) {
        out.streaming = true;
        HttpParser::splitThinkTags(ndAnswer, out.thinkingText, out.responseText);
        return;
    }

    out.responseText = prettyTruncated(body, 4096);
}

} // namespace

bool HttpParser::looksLikeHttpRequest(const QByteArray &data) {
    static const char *methods[] = {
        "GET ", "POST ", "PUT ", "PATCH ", "DELETE ", "HEAD ", "OPTIONS "
    };
    for (const char *m : methods) {
        if (data.startsWith(m))
            return true;
    }
    return false;
}

bool HttpParser::looksLikeHttpResponse(const QByteArray &data) {
    return data.startsWith("HTTP/1.") || data.startsWith("HTTP/2 ");
}

QByteArray HttpParser::decodeChunked(const QByteArray &body) {
    QByteArray out;
    int pos = 0;
    const int n = body.size();
    while (pos < n) {
        const int lineEnd = body.indexOf("\r\n", pos);
        if (lineEnd < 0)
            break;
        QByteArray sizeStr = body.mid(pos, lineEnd - pos).trimmed();
        const int semi = sizeStr.indexOf(';');
        if (semi >= 0)
            sizeStr = sizeStr.left(semi).trimmed();
        bool ok = false;
        const int chunkSize = sizeStr.toInt(&ok, 16);
        if (!ok || chunkSize < 0)
            return body; // Not actually chunked; return original safely.
        pos = lineEnd + 2;
        if (chunkSize == 0)
            break;
        const int avail = qMin(chunkSize, n - pos);
        out.append(body.constData() + pos, avail);
        pos += avail;
        if (pos + 2 <= n && body[pos] == '\r' && body[pos + 1] == '\n')
            pos += 2;
    }
    return out;
}

QHash<QString, QString> HttpParser::parseHeaders(const QByteArray &headerBlock) {
    QHash<QString, QString> headers;
    const QList<QByteArray> lines = headerBlock.split('\n');
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QString key = QString::fromLatin1(line.left(colon)).trimmed().toLower();
        const QString val = QString::fromLatin1(line.mid(colon + 1)).trimmed();
        headers.insert(key, val);
    }
    return headers;
}

void HttpParser::splitThinkTags(const QString &input, QString &thinkingOut, QString &answerOut) {
    const int openIdx = input.indexOf(QLatin1String("<think>"));
    if (openIdx < 0) {
        thinkingOut.clear();
        answerOut = input;
        return;
    }
    const int contentStart = openIdx + 7;
    const int closeIdx = input.indexOf(QLatin1String("</think>"), contentStart);
    if (closeIdx < 0) {
        // Still streaming inside the thinking block.
        thinkingOut = input.mid(contentStart).trimmed();
        answerOut = input.left(openIdx).trimmed();
        return;
    }
    thinkingOut = input.mid(contentStart, closeIdx - contentStart).trimmed();
    QString rest = input.left(openIdx) + input.mid(closeIdx + 8);
    answerOut = rest.trimmed();
}

QString HttpParser::formatBytes(quint64 bytes) {
    if (bytes >= 1024ULL * 1024ULL * 1024ULL)
        return QStringLiteral("%1 GiB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (bytes >= 1024ULL * 1024ULL)
        return QStringLiteral("%1 MiB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
    if (bytes >= 1024ULL)
        return QStringLiteral("%1 KiB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 B").arg(bytes);
}

bool HttpParser::parseRequest(const QByteArray &raw, ParsedExchange &out) {
    const int sep = raw.indexOf("\r\n\r\n");
    if (sep < 0)
        return false;

    const QByteArray headerBlock = raw.left(sep);
    const int firstLineEnd = headerBlock.indexOf("\r\n");
    const QByteArray startLine = firstLineEnd > 0 ? headerBlock.left(firstLineEnd) : headerBlock;
    const QList<QByteArray> parts = startLine.split(' ');
    if (parts.size() < 2)
        return false;

    out.method = QString::fromLatin1(parts[0]);
    out.path = QString::fromLatin1(parts[1]);
    out.requestBytes = static_cast<quint64>(raw.size());

    const QHash<QString, QString> headers = parseHeaders(headerBlock);
    const QString contentType = headers.value(QLatin1String("content-type"));
    const bool isChunked = headers.value(QLatin1String("transfer-encoding")).contains(QLatin1String("chunked"), Qt::CaseInsensitive);

    QByteArray body = raw.mid(sep + 4);
    if (isChunked)
        body = decodeChunked(body);

    if (isBinaryContentType(contentType)) {
        out.promptText = QStringLiteral("[%1 · %2]").arg(contentType, formatBytes(static_cast<quint64>(body.size())));
        out.rawRequest = QString::fromUtf8(headerBlock) + QStringLiteral("\n\n") + out.promptText;
        return true;
    }

    out.rawRequest = prettyTruncated(raw);
    if (body.isEmpty())
        return true;

    if (contentType.contains(QLatin1String("json"), Qt::CaseInsensitive) || body.trimmed().startsWith('{'))
        parseJsonRequest(body, out);
    else
        out.promptText = prettyTruncated(body, 4096);
    return true;
}

bool HttpParser::parseResponse(const QByteArray &raw, ParsedExchange &out) {
    const int sep = raw.indexOf("\r\n\r\n");
    if (sep < 0)
        return false;

    const QByteArray headerBlock = raw.left(sep);
    const int firstLineEnd = headerBlock.indexOf("\r\n");
    const QByteArray startLine = firstLineEnd > 0 ? headerBlock.left(firstLineEnd) : headerBlock;
    const QList<QByteArray> parts = startLine.split(' ');
    if (parts.size() >= 2)
        out.statusCode = parts[1].toInt();
    out.responseBytes = static_cast<quint64>(raw.size());

    const QHash<QString, QString> headers = parseHeaders(headerBlock);
    const QString contentType = headers.value(QLatin1String("content-type"));
    const bool isChunked = headers.value(QLatin1String("transfer-encoding")).contains(QLatin1String("chunked"), Qt::CaseInsensitive);

    QByteArray body = raw.mid(sep + 4);
    if (isChunked)
        body = decodeChunked(body);

    if (isBinaryContentType(contentType)) {
        out.responseText = QStringLiteral("[%1 · %2]").arg(contentType, formatBytes(static_cast<quint64>(body.size())));
        out.rawResponse = QString::fromUtf8(headerBlock) + QStringLiteral("\n\n") + out.responseText;
        return true;
    }

    out.rawResponse = prettyTruncated(raw);
    if (body.isEmpty())
        return true;

    if (contentType.contains(QLatin1String("text/event-stream"), Qt::CaseInsensitive)
        || body.trimmed().startsWith("data:")) {
        parseSseResponse(body, out);
    } else {
        parseJsonOrNdjsonResponse(body, out);
    }
    return true;
}
