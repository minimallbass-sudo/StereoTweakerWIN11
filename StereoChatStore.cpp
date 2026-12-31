#include "StereoChatStore.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>

StereoChatStore& StereoChatStore::instance() {
    static StereoChatStore s;
    if (!s.m_loaded) s.load();
    return s;
}

StereoChatStore::StereoChatStore() = default;

QString StereoChatStore::storageFilePath() const {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty()) dir = QDir::homePath() + "/AppData/Roaming/StereoTipLab/StereoTweaker";
    QDir().mkpath(dir);
    return dir + "/stereo_chats.json";
}

QString StereoChatStore::generateSalt() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString StereoChatStore::hashPassword(const QString& password, const QString& salt) {
    QByteArray cur = (salt + "::" + password + "::StereoTweakerChatV1").toUtf8();
    for (int i = 0; i < 2048; ++i) {
        cur = QCryptographicHash::hash(cur, QCryptographicHash::Sha256);
    }
    return QString::fromLatin1(cur.toHex());
}

QByteArray StereoChatStore::xorKeystream(const QByteArray& data, const QString& password, const QString& salt) {
    QByteArray out(data.size(), Qt::Uninitialized);
    QByteArray seed = QCryptographicHash::hash((password + "|" + salt + "|KEY").toUtf8(), QCryptographicHash::Sha256);
    QByteArray block;
    quint32 counter = 0;
    int pos = 0;
    while (pos < data.size()) {
        QByteArray inp = seed;
        inp.append(reinterpret_cast<const char*>(&counter), sizeof(counter));
        block = QCryptographicHash::hash(inp, QCryptographicHash::Sha256);
        ++counter;
        const int take = qMin(block.size(), data.size() - pos);
        for (int i = 0; i < take; ++i) {
            out[pos + i] = static_cast<char>(data[pos + i] ^ block[i]);
        }
        pos += take;
    }
    return out;
}

QString StereoChatStore::encryptMessages(const QVector<ChatMessage>& msgs, const QString& password, const QString& salt) {
    QJsonArray arr;
    for (const auto& m : msgs) {
        QJsonObject o;
        o["role"] = m.role;
        o["text"] = m.text;
        o["ts"] = m.timestampMs;
        if (!m.provider.isEmpty()) o["provider"] = m.provider;
        arr.append(o);
    }
    QJsonObject wrap;
    wrap["magic"] = "STCHAT1";
    wrap["msgs"] = arr;
    const QByteArray plain = QJsonDocument(wrap).toJson(QJsonDocument::Compact);
    const QByteArray enc = xorKeystream(plain, password, salt);
    return QString::fromLatin1(enc.toBase64());
}

bool StereoChatStore::decryptMessages(const QString& payloadB64, const QString& password, const QString& salt, QVector<ChatMessage>* outMsgs) {
    if (payloadB64.isEmpty()) {
        if (outMsgs) outMsgs->clear();
        return true;
    }
    const QByteArray enc = QByteArray::fromBase64(payloadB64.toLatin1());
    const QByteArray plain = xorKeystream(enc, password, salt);
    QJsonParseError err{};
    QJsonDocument doc = QJsonDocument::fromJson(plain, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const QJsonObject wrap = doc.object();
    if (wrap.value("magic").toString() != "STCHAT1") return false;
    QVector<ChatMessage> msgs;
    for (const QJsonValue& v : wrap.value("msgs").toArray()) {
        const QJsonObject o = v.toObject();
        ChatMessage m;
        m.role = o.value("role").toString();
        m.text = o.value("text").toString();
        m.timestampMs = static_cast<qint64>(o.value("ts").toDouble(0));
        m.provider = o.value("provider").toString();
        msgs.append(m);
    }
    if (outMsgs) *outMsgs = msgs;
    return true;
}

void StereoChatStore::load() {
    m_loaded = true;
    m_folders.clear();
    m_sessions.clear();

    QFile f(storageFilePath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonParseError err{};
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    f.close();
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return;

    const QJsonObject root = doc.object();
    for (const QJsonValue& v : root.value("folders").toArray()) {
        const QJsonObject o = v.toObject();
        ChatFolder fld;
        fld.id = o.value("id").toString();
        fld.name = o.value("name").toString();
        fld.colorHex = o.value("color").toString("#60CDFF");
        fld.passwordHash = o.value("pwHash").toString();
        fld.salt = o.value("salt").toString();
        fld.order = o.value("order").toInt(0);
        if (!fld.id.isEmpty() && !fld.name.isEmpty()) m_folders.append(fld);
    }

    for (const QJsonValue& v : root.value("sessions").toArray()) {
        const QJsonObject o = v.toObject();
        ChatSession s;
        s.id = o.value("id").toString();
        s.title = o.value("title").toString("Новый чат");
        s.folderId = o.value("folderId").toString();
        s.colorHex = o.value("color").toString();
        s.createdMs = static_cast<qint64>(o.value("createdMs").toDouble(0));
        s.updatedMs = static_cast<qint64>(o.value("updatedMs").toDouble(0));
        s.passwordHash = o.value("pwHash").toString();
        s.salt = o.value("salt").toString();
        s.encryptedPayload = o.value("enc").toString();
        if (s.encryptedPayload.isEmpty()) {
            for (const QJsonValue& mv : o.value("messages").toArray()) {
                const QJsonObject mo = mv.toObject();
                ChatMessage m;
                m.role = mo.value("role").toString();
                m.text = mo.value("text").toString();
                m.timestampMs = static_cast<qint64>(mo.value("ts").toDouble(0));
                m.provider = mo.value("provider").toString();
                s.messages.append(m);
            }
        }
        if (!s.id.isEmpty()) m_sessions.append(s);
    }
}

bool StereoChatStore::save() const {
    QJsonObject root;
    root["version"] = 1;

    QJsonArray fArr;
    for (const auto& fld : m_folders) {
        QJsonObject o;
        o["id"] = fld.id;
        o["name"] = fld.name;
        o["color"] = fld.colorHex;
        if (!fld.passwordHash.isEmpty()) {
            o["pwHash"] = fld.passwordHash;
            o["salt"] = fld.salt;
        }
        o["order"] = fld.order;
        fArr.append(o);
    }
    root["folders"] = fArr;

    QJsonArray sArr;
    for (const auto& s : m_sessions) {
        QJsonObject o;
        o["id"] = s.id;
        o["title"] = s.title;
        if (!s.folderId.isEmpty()) o["folderId"] = s.folderId;
        if (!s.colorHex.isEmpty()) o["color"] = s.colorHex;
        o["createdMs"] = s.createdMs;
        o["updatedMs"] = s.updatedMs;

        // Определяем, нужно ли шифровать (свой пароль или пароль папки)
        QString activePw;
        QString activeSalt;
        bool hasProtection = false;

        if (!s.passwordHash.isEmpty()) {
            hasProtection = true;
            o["pwHash"] = s.passwordHash;
            o["salt"] = s.salt;
            activePw = m_unlockedSessionPasswords.value(s.id);
            activeSalt = s.salt;
        } else if (!s.folderId.isEmpty()) {
            if (const ChatFolder* fld = findFolder(s.folderId)) {
                if (fld->hasPassword()) {
                    hasProtection = true;
                    activePw = m_unlockedFolderPasswords.value(fld->id);
                    activeSalt = fld->salt;
                }
            }
        }

        if (hasProtection) {
            if (!activePw.isEmpty()) {
                o["enc"] = encryptMessages(s.messages, activePw, activeSalt);
            } else {
                o["enc"] = s.encryptedPayload;
            }
        } else {
            QJsonArray mArr;
            for (const auto& m : s.messages) {
                QJsonObject mo;
                mo["role"] = m.role;
                mo["text"] = m.text;
                mo["ts"] = m.timestampMs;
                if (!m.provider.isEmpty()) mo["provider"] = m.provider;
                mArr.append(mo);
            }
            o["messages"] = mArr;
        }
        sArr.append(o);
    }
    root["sessions"] = sArr;

    QFile f(storageFilePath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    f.close();
    return true;
}

ChatFolder* StereoChatStore::findFolder(const QString& folderId) {
    for (auto& f : m_folders) if (f.id == folderId) return &f;
    return nullptr;
}

const ChatFolder* StereoChatStore::findFolder(const QString& folderId) const {
    for (const auto& f : m_folders) if (f.id == folderId) return &f;
    return nullptr;
}

QString StereoChatStore::createFolder(const QString& name, const QString& colorHex) {
    ChatFolder f;
    f.id = "fld_" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(10);
    f.name = name.trimmed().isEmpty() ? "Новая папка" : name.trimmed();
    f.colorHex = colorHex.isEmpty() ? "#60CDFF" : colorHex;
    f.order = m_folders.size();
    m_folders.append(f);
    save();
    return f.id;
}

bool StereoChatStore::renameFolder(const QString& folderId, const QString& newName) {
    ChatFolder* f = findFolder(folderId);
    if (!f || newName.trimmed().isEmpty()) return false;
    f->name = newName.trimmed();
    return save();
}

bool StereoChatStore::setFolderColor(const QString& folderId, const QString& colorHex) {
    ChatFolder* f = findFolder(folderId);
    if (!f) return false;
    f->colorHex = colorHex;
    return save();
}

bool StereoChatStore::deleteFolder(const QString& folderId, bool deleteChatsInside) {
    if (isFolderLocked(folderId)) return false;
    for (int i = 0; i < m_folders.size(); ++i) {
        if (m_folders[i].id == folderId) {
            m_folders.removeAt(i);
            m_unlockedFolderPasswords.remove(folderId);
            if (deleteChatsInside) {
                for (int j = m_sessions.size() - 1; j >= 0; --j) {
                    if (m_sessions[j].folderId == folderId) {
                        if (isSessionLocked(m_sessions[j].id)) {
                            // Заблокированные чаты никогда не удаляются — переносим в корень
                            m_sessions[j].folderId.clear();
                            continue;
                        }
                        m_unlockedSessionPasswords.remove(m_sessions[j].id);
                        m_sessions.removeAt(j);
                    }
                }
            } else {
                for (auto& s : m_sessions) {
                    if (s.folderId == folderId) s.folderId.clear();
                }
            }
            return save();
        }
    }
    return false;
}

ChatSession* StereoChatStore::findSession(const QString& sessionId) {
    for (auto& s : m_sessions) if (s.id == sessionId) return &s;
    return nullptr;
}

const ChatSession* StereoChatStore::findSession(const QString& sessionId) const {
    for (const auto& s : m_sessions) if (s.id == sessionId) return &s;
    return nullptr;
}

QString StereoChatStore::createSession(const QString& title, const QString& folderId, const QString& colorHex) {
    ChatSession s;
    s.id = "chat_" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(10);
    s.title = title.trimmed().isEmpty()
        ? QString("Чат %1").arg(QDateTime::currentDateTime().toString("dd.MM HH:mm"))
        : title.trimmed();
    s.folderId = folderId;
    s.colorHex = colorHex;
    s.createdMs = QDateTime::currentMSecsSinceEpoch();
    s.updatedMs = s.createdMs;
    m_sessions.prepend(s);
    save();
    return s.id;
}

bool StereoChatStore::renameSession(const QString& sessionId, const QString& newTitle) {
    ChatSession* s = findSession(sessionId);
    if (!s || newTitle.trimmed().isEmpty()) return false;
    s->title = newTitle.trimmed();
    s->updatedMs = QDateTime::currentMSecsSinceEpoch();
    return save();
}

bool StereoChatStore::moveSessionToFolder(const QString& sessionId, const QString& folderId) {
    ChatSession* s = findSession(sessionId);
    if (!s) return false;
    s->folderId = folderId;
    s->updatedMs = QDateTime::currentMSecsSinceEpoch();
    return save();
}

bool StereoChatStore::setSessionColor(const QString& sessionId, const QString& colorHex) {
    ChatSession* s = findSession(sessionId);
    if (!s) return false;
    s->colorHex = colorHex;
    return save();
}

bool StereoChatStore::deleteSession(const QString& sessionId) {
    if (isSessionLocked(sessionId)) return false;
    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions[i].id == sessionId) {
            m_sessions.removeAt(i);
            m_unlockedSessionPasswords.remove(sessionId);
            return save();
        }
    }
    return false;
}

bool StereoChatStore::appendMessage(const QString& sessionId, const QString& role, const QString& text, const QString& provider) {
    ChatSession* s = findSession(sessionId);
    if (!s || isSessionLocked(sessionId)) return false;
    ChatMessage m;
    m.role = role;
    m.text = text;
    m.timestampMs = QDateTime::currentMSecsSinceEpoch();
    m.provider = provider;
    s->messages.append(m);
    s->updatedMs = m.timestampMs;
    // Автозаголовок по первому вопросу пользователя, если заголовок дефолтный
    if (role == "user" && s->messages.size() == 1 && s->title.startsWith("Чат ")) {
        QString autoTitle = text.simplified().left(42);
        if (text.simplified().size() > 42) autoTitle += "…";
        if (!autoTitle.isEmpty()) s->title = autoTitle;
    }
    return save();
}

bool StereoChatStore::isFolderLocked(const QString& folderId) const {
    const ChatFolder* f = findFolder(folderId);
    if (!f || !f->hasPassword()) return false;
    return !m_unlockedFolderPasswords.contains(folderId);
}

bool StereoChatStore::isSessionProtected(const QString& sessionId) const {
    const ChatSession* s = findSession(sessionId);
    if (!s) return false;
    if (s->hasOwnPassword()) return true;
    if (!s->folderId.isEmpty()) {
        if (const ChatFolder* f = findFolder(s->folderId)) {
            if (f->hasPassword()) return true;
        }
    }
    return false;
}

bool StereoChatStore::isSessionLocked(const QString& sessionId) const {
    const ChatSession* s = findSession(sessionId);
    if (!s) return false;
    if (s->hasOwnPassword()) {
        return !m_unlockedSessionPasswords.contains(sessionId);
    }
    if (!s->folderId.isEmpty()) {
        if (const ChatFolder* f = findFolder(s->folderId)) {
            if (f->hasPassword()) return !m_unlockedFolderPasswords.contains(f->id);
        }
    }
    return false;
}

bool StereoChatStore::setFolderPassword(const QString& folderId, const QString& newPassword) {
    ChatFolder* f = findFolder(folderId);
    if (!f) return false;
    if (isFolderLocked(folderId)) return false;

    if (newPassword.isEmpty()) {
        f->passwordHash.clear();
        f->salt.clear();
        m_unlockedFolderPasswords.remove(folderId);
        for (auto& s : m_sessions) {
            if (s.folderId == folderId && !s.hasOwnPassword()) {
                s.encryptedPayload.clear();
            }
        }
    } else {
        f->salt = generateSalt();
        f->passwordHash = hashPassword(newPassword, f->salt);
        m_unlockedFolderPasswords.insert(folderId, newPassword);
    }
    return save();
}

bool StereoChatStore::unlockFolder(const QString& folderId, const QString& password) {
    ChatFolder* f = findFolder(folderId);
    if (!f || !f->hasPassword()) return true;
    if (hashPassword(password, f->salt) != f->passwordHash) return false;
    m_unlockedFolderPasswords.insert(folderId, password);
    for (auto& s : m_sessions) {
        if (s.folderId == folderId && !s.hasOwnPassword() && !s.encryptedPayload.isEmpty()) {
            decryptMessages(s.encryptedPayload, password, f->salt, &s.messages);
        }
    }
    return true;
}

void StereoChatStore::lockFolder(const QString& folderId) {
    save();
    m_unlockedFolderPasswords.remove(folderId);
    for (auto& s : m_sessions) {
        if (s.folderId == folderId && !s.hasOwnPassword()) {
            s.messages.clear();
        }
    }
}

bool StereoChatStore::setSessionPassword(const QString& sessionId, const QString& newPassword) {
    ChatSession* s = findSession(sessionId);
    if (!s || isSessionLocked(sessionId)) return false;

    if (newPassword.isEmpty()) {
        s->passwordHash.clear();
        s->salt.clear();
        s->encryptedPayload.clear();
        m_unlockedSessionPasswords.remove(sessionId);
    } else {
        s->salt = generateSalt();
        s->passwordHash = hashPassword(newPassword, s->salt);
        m_unlockedSessionPasswords.insert(sessionId, newPassword);
        s->encryptedPayload = encryptMessages(s->messages, newPassword, s->salt);
    }
    return save();
}

bool StereoChatStore::unlockSession(const QString& sessionId, const QString& password) {
    ChatSession* s = findSession(sessionId);
    if (!s) return false;
    if (s->hasOwnPassword()) {
        if (hashPassword(password, s->salt) != s->passwordHash) return false;
        m_unlockedSessionPasswords.insert(sessionId, password);
        if (!s->encryptedPayload.isEmpty()) {
            decryptMessages(s->encryptedPayload, password, s->salt, &s->messages);
        }
        return true;
    }
    if (!s->folderId.isEmpty()) {
        return unlockFolder(s->folderId, password);
    }
    return true;
}

void StereoChatStore::lockSession(const QString& sessionId) {
    ChatSession* s = findSession(sessionId);
    if (!s) return;
    save();
    if (s->hasOwnPassword()) {
        m_unlockedSessionPasswords.remove(sessionId);
        s->messages.clear();
    } else if (!s->folderId.isEmpty()) {
        lockFolder(s->folderId);
    }
}

void StereoChatStore::lockAll() {
    save();
    m_unlockedSessionPasswords.clear();
    m_unlockedFolderPasswords.clear();
    for (auto& s : m_sessions) {
        if (isSessionProtected(s.id)) s.messages.clear();
    }
}

QString StereoChatStore::effectiveSessionColor(const ChatSession& s) const {
    if (!s.colorHex.isEmpty()) return s.colorHex;
    if (!s.folderId.isEmpty()) {
        if (const ChatFolder* f = findFolder(s.folderId)) {
            if (!f->colorHex.isEmpty()) return f->colorHex;
        }
    }
    return "#60CDFF";
}

QVector<ChatSearchHit> StereoChatStore::searchMessages(const QString& query,
                                                       const QString& folderFilter,
                                                       const QString& colorFilter) const {
    QVector<ChatSearchHit> hits;
    const QString q = query.trimmed();
    for (const auto& s : m_sessions) {
        if (!folderFilter.isEmpty() && folderFilter != "__all__") {
            if (folderFilter == "__root__" && !s.folderId.isEmpty()) continue;
            if (folderFilter != "__root__" && s.folderId != folderFilter) continue;
        }
        const QString col = effectiveSessionColor(s);
        if (!colorFilter.isEmpty() && colorFilter != "__all__" && col.compare(colorFilter, Qt::CaseInsensitive) != 0) {
            continue;
        }
        // Заблокированные чаты скрыты из поиска до разблокировки
        if (isSessionLocked(s.id)) continue;

        if (q.isEmpty()) {
            ChatSearchHit h;
            h.sessionId = s.id;
            h.sessionTitle = s.title;
            h.folderId = s.folderId;
            h.colorHex = col;
            h.role = s.messages.isEmpty() ? "system" : s.messages.last().role;
            h.snippet = s.messages.isEmpty() ? "(пустой чат)" : s.messages.last().text.simplified().left(140);
            h.timestampMs = s.updatedMs;
            hits.append(h);
            continue;
        }

        bool titleMatched = s.title.contains(q, Qt::CaseInsensitive);
        bool anyMsgMatched = false;
        for (const auto& m : s.messages) {
            if (m.text.contains(q, Qt::CaseInsensitive)) {
                anyMsgMatched = true;
                ChatSearchHit h;
                h.sessionId = s.id;
                h.sessionTitle = s.title;
                h.folderId = s.folderId;
                h.colorHex = col;
                h.role = m.role;
                h.snippet = m.text.simplified().left(160);
                h.timestampMs = m.timestampMs;
                hits.append(h);
            }
        }
        if (titleMatched && !anyMsgMatched) {
            ChatSearchHit h;
            h.sessionId = s.id;
            h.sessionTitle = s.title;
            h.folderId = s.folderId;
            h.colorHex = col;
            h.role = "title";
            h.snippet = s.messages.isEmpty() ? "(совпадение в названии чата)" : s.messages.last().text.simplified().left(140);
            h.timestampMs = s.updatedMs;
            hits.append(h);
        }
    }
    std::sort(hits.begin(), hits.end(), [](const ChatSearchHit& a, const ChatSearchHit& b) {
        return a.timestampMs > b.timestampMs;
    });
    return hits;
}
