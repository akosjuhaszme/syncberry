// SPDX-License-Identifier: MIT
#include "BackgroundTimer.h"
#include "Feedback.h"
#include "KeySharing.h"
#include "SyncController.h"

#include <QTextCodec>
#include <QTimer>
#include <bb/cascades/AbstractCover>
#include <bb/cascades/AbstractPane>
#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>

using namespace bb::cascades;

Q_DECL_EXPORT int main(int argc, char **argv)
{
    // Qt 4 reads C string literals as Latin-1 by default; our sources are UTF-8.
    QTextCodec::setCodecForCStrings(QTextCodec::codecForName("UTF-8"));
    QTextCodec::setCodecForTr(QTextCodec::codecForName("UTF-8"));
    Application app(argc, argv);
    QCoreApplication::setOrganizationName("SyncBerry");
    QCoreApplication::setApplicationName("SyncBerry");
    SyncController sync(SyncController::Foreground);
    BackgroundTimer background;
    QObject::connect(&background, SIGNAL(message(QString)), &sync, SLOT(note(QString)));
    QTimer::singleShot(3000, &background, SLOT(ensure()));
    QObject::connect(&app, SIGNAL(fullscreen()), &background, SLOT(ensure()));
    QObject::connect(&app, SIGNAL(fullscreen()), &sync, SLOT(refresh()));
    Feedback feedback("akosjuhaszme+bb@gmail.com", "https://github.com/akosjuhaszme/syncberry/issues/new/choose", true);
    QmlDocument *qml = QmlDocument::create("asset:///main.qml").parent(&app);
    qml->setContextProperty("sync", &sync);
    qml->setContextProperty("_feedback", &feedback);
    qml->setContextProperty("background", &background);
    AbstractPane *root = qml->createRootObject<AbstractPane>();
    Application::instance()->setScene(root);
    Application::instance()->setMenuEnabled(true);
    KeySharing keySharing(&sync);
    QObject::connect(&keySharing, SIGNAL(message(QString)), &sync, SLOT(note(QString)));
    // Active Frame on the home screen.
    QmlDocument *coverQml = QmlDocument::create("asset:///cover.qml").parent(&app);
    coverQml->setContextProperty("sync", &sync);
    AbstractCover *cover = coverQml->hasErrors() ? 0 : coverQml->createRootObject<AbstractCover>();
    if (cover)
        Application::instance()->setCover(cover);
    else // the system then shows a small picture of the app itself
        sync.note("home screen frame: could not be created");
    return Application::exec();
}
