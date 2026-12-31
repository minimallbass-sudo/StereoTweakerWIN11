#pragma once
#include <QString>
#include <QVector>
#include <QSet>
#include <QStringList>

struct ChatMessage {
    QString role;        // "user", "assistant", "system"
    QString text;
    qint64 timestampMs = 0;
    QString provider;
};

struct ChatFolder {
    QString id;
    QString name;
    QString colorHex = "#60CDFF";
    QString passwordHash; // пусто = без пароля
    QString salt;
    int order = 0;

    bool hasPassword() const { return !passwordHash.isEmpty(); }
};

struct ChatSession {
    QString id;
    QString title;
    QString folderId;     // пусто = корень (без папки)
    QString colorHex;     // пусто = наследует цвет папки или по умолчанию
    qint64 createdMs = 0;
    qint64 updatedMs = 0;
    QString passwordHash; // пусто = без индивидуального пароля
    QString salt;
    QString encryptedPayload; // Base64 зашифрованного JSON-массива сообщений (если установлен пароль)
    QVector<ChatMessage> messages; // заполнено в памяти, если без пароля или разблокировано

    bool hasOwnPassword() const { return !passwordHash.isEmpty(); }
};

struct ChatSearchHit {
    QString sessionId;
    QString sessionTitle;
    QString folderId;
    QString colorHex;
    QString role;
    QString snippet;
    qint64 timestampMs = 0;
};

// Хранилище чатов Stereo Agent с папками, цветами, поиском и локальным шифрованием паролем
class StereoChatStore {
public:
    static StereoChatStore& instance();

    QString storageFilePath() const;
    void load();
    bool save() const;

    // Папки
    const QVector<ChatFolder>& folders() const { return m_folders; }
    ChatFolder* findFolder(const QString& folderId);
    const ChatFolder* findFolder(const QString& folderId) const;
    QString createFolder(const QString& name, const QString& colorHex = "#60CDFF");
    bool renameFolder(const QString& folderId, const QString& newName);
    bool setFolderColor(const QString& folderId, const QString& colorHex);
    bool deleteFolder(const QString& folderId, bool deleteChatsInside = false);

    // Чаты
    const QVector<ChatSession>& sessions() const { return m_sessions; }
    ChatSession* findSession(const QString& sessionId);
    const ChatSession* findSession(const QString& sessionId) const;
    QString createSession(const QString& title = QString(), const QString& folderId = QString(), const QString& colorHex = QString());
    bool renameSession(const QString& sessionId, const QString& newTitle);
    bool moveSessionToFolder(const QString& sessionId, const QString& folderId);
    bool setSessionColor(const QString& sessionId, const QString& colorHex);
    bool deleteSession(const QString& sessionId);
    bool appendMessage(const QString& sessionId, const QString& role, const QString& text, const QString& provider = QString());

    // Пароли и шифрование (сессионная разблокировка)
    bool isFolderLocked(const QString& folderId) const;
    bool isSessionProtected(const QString& sessionId) const; // свой пароль или пароль папки
    bool isSessionLocked(const QString& sessionId) const;    // защищён и не разблокирован в текущей сессии

    bool setFolderPassword(const QString& folderId, const QString& newPassword); // пустой пароль = снять
    bool unlockFolder(const QString& folderId, const QString& password);
    void lockFolder(const QString& folderId);

    bool setSessionPassword(const QString& sessionId, const QString& newPassword); // пустой пароль = снять
    bool unlockSession(const QString& sessionId, const QString& password);
    void lockSession(const QString& sessionId);
    void lockAll();

    // Поиск по названиям и ключевым словам в сообщениях (зашифрованные и заблокированные чаты пропускаются)
    QVector<ChatSearchHit> searchMessages(const QString& query,
                                          const QString& folderFilter = QString(),
                                          const QString& colorFilter = QString()) const;

    // Вспомогательные
    QString effectiveSessionColor(const ChatSession& s) const;

private:
    StereoChatStore();
    static QString hashPassword(const QString& password, const QString& salt);
    static QString generateSalt();
    static QString encryptMessages(const QVector<ChatMessage>& msgs, const QString& password, const QString& salt);
    static bool decryptMessages(const QString& payloadB64, const QString& password, const QString& salt, QVector<ChatMessage>* outMsgs);
    static QByteArray xorKeystream(const QByteArray& data, const QString& password, const QString& salt);

    QVector<ChatFolder> m_folders;
    QVector<ChatSession> m_sessions;
    QHash<QString, QString> m_unlockedSessionPasswords; // sessionId -> password (только в RAM)
    QHash<QString, QString> m_unlockedFolderPasswords;  // folderId -> password (только в RAM)
    bool m_loaded = false;
};
