// SPDX-License-Identifier: MIT
#include "KeySharing.h"
#include "KeyMessage.h"
#include "SyncController.h"

#include <bb/system/InvokeManager>
#include <bb/system/InvokeTargetReply>
#include <bb/system/SystemDialog>
#include <bb/system/SystemUiButton>

using namespace bb::system;

KeySharing::KeySharing(SyncController *sync, QObject *parent)
    : QObject(parent), m_sync(sync), m_invoke(new InvokeManager(this)), m_dialog(0)
{
    connect(m_invoke, SIGNAL(invoked(const bb::system::InvokeRequest &)), this, SLOT(onInvoked(const bb::system::InvokeRequest &)));
}

void KeySharing::onInvoked(const InvokeRequest &request)
{
    if (request.mimeType() != KEY_ASK_TYPE || !keyNonceOk(request.data()))
        return;
    m_nonce = request.data();
    if (!m_sync->hasNotion()) {
        emit message("DayBerry asked for the Notion key, but there is none here");
        reply("none");
        return;
    }
    if (!m_dialog) { // only now: made at the start, it may keep the app menu from opening
        m_dialog = new SystemDialog(tr("Allow"), tr("Don't allow"), this);
        connect(m_dialog, SIGNAL(finished(bb::system::SystemUiResult::Type)), this, SLOT(onAnswered(bb::system::SystemUiResult::Type)));
        m_dialog->setTitle(tr("Give the Notion key to DayBerry?"));
        m_dialog->setBody(tr("DayBerry, the journal app, can then use Notion with the same key. Allow this only if you just asked for it in DayBerry."));
    }
    m_dialog->show();
}

void KeySharing::onAnswered(SystemUiResult::Type result)
{
    if (m_nonce.isEmpty())
        return;
    if (result == SystemUiResult::ConfirmButtonSelection) {
        emit message("Notion key given to DayBerry");
        reply("key", m_sync->notionToken());
    } else {
        reply("refused");
    }
}

// Always goes to DayBerry, whoever asked.
void KeySharing::reply(const QByteArray &answer, const QByteArray &key)
{
    InvokeRequest request;
    request.setTarget(KEY_GIVE_TARGET);
    request.setAction(KEY_ACTION);
    request.setMimeType(KEY_GIVE_TYPE);
    request.setData(keyReply(m_nonce, answer, key));
    m_nonce.clear();
    InvokeTargetReply *sent = m_invoke->invoke(request);
    if (!sent) {
        emit message("DayBerry could not be opened");
        return;
    }
    sent->setParent(this);
    connect(sent, SIGNAL(finished()), this, SLOT(onSent()));
}

void KeySharing::onSent()
{
    InvokeTargetReply *sent = static_cast<InvokeTargetReply *>(sender());
    if (sent->error() != InvokeReplyError::None)
        emit message(QString("DayBerry could not be opened (error %1)").arg(int(sent->error())));
    sent->deleteLater();
}
