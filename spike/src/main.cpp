// SPDX-License-Identifier: MIT
#include "NotebookTester.h"

#include <bb/cascades/AbstractPane>
#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>
#include <QTextCodec>

using namespace bb::cascades;

Q_DECL_EXPORT int main(int argc, char **argv)
{
    // Qt 4 reads C string literals as Latin-1 by default; our sources are UTF-8.
    QTextCodec::setCodecForCStrings(QTextCodec::codecForName("UTF-8"));
    QTextCodec::setCodecForTr(QTextCodec::codecForName("UTF-8"));
    Application app(argc, argv);
    NotebookTester tester;
    QmlDocument *qml = QmlDocument::create("asset:///main.qml").parent(&app);
    qml->setContextProperty("tester", &tester);
    AbstractPane *root = qml->createRootObject<AbstractPane>();
    Application::instance()->setScene(root);
    return Application::exec();
}
