// SPDX-License-Identifier: MIT
// How DayBerry asks SyncBerry for the Notion key. The same file is in both apps.
// The key travels only in an invocation addressed to DayBerry, never through a file or the clipboard.
#ifndef KEYMESSAGE_H
#define KEYMESSAGE_H

#include <QByteArray>
#include <QList>

#define KEY_ACTION "bb.action.OPEN"
#define KEY_ASK_TARGET "com.github.akosjuhaszme.syncberry.key"
#define KEY_ASK_TYPE "application/vnd.syncberry.notion-key-request"
#define KEY_GIVE_TARGET "com.github.akosjuhaszme.dayberry.key"
#define KEY_GIVE_TYPE "application/vnd.dayberry.notion-key"

// The question is a random number, which the answer has to repeat: DayBerry takes no key it did not ask for.
inline bool keyNonceOk(const QByteArray &nonce)
{
    if (nonce.size() != 32)
        return false;
    for (int i = 0; i < nonce.size(); ++i)
        if (!((nonce.at(i) >= '0' && nonce.at(i) <= '9') || (nonce.at(i) >= 'a' && nonce.at(i) <= 'f')))
            return false;
    return true;
}

// answer: "key", "none" (SyncBerry has no key) or "refused"
inline QByteArray keyReply(const QByteArray &nonce, const QByteArray &answer, const QByteArray &key = QByteArray())
{
    return nonce + "\n" + answer + "\n" + key;
}

// The answer; empty if it does not belong to the question.
inline QByteArray keyParse(const QByteArray &reply, const QByteArray &nonce, QByteArray *key)
{
    const QList<QByteArray> parts = reply.split('\n');
    if (parts.size() != 3 || !keyNonceOk(nonce) || parts.at(0) != nonce)
        return QByteArray();
    if (parts.at(1) == "key") {
        if (parts.at(2).isEmpty())
            return QByteArray();
        *key = parts.at(2);
    } else if (parts.at(1) != "none" && parts.at(1) != "refused") {
        return QByteArray();
    }
    return parts.at(1);
}

#endif
