// Copyright (c) 2026 Alan Morford <alan-morford@users.noreply.github.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

// What the shell copies is on the compositor's selection, which is the
// clipboard of its clients, as text by the names they ask for.

#include "applicationclipboard.h"
#include "compositorclient.h"

#include <QMimeData>
#include <QtTest>
#include <QWaylandCompositor>

#include <unistd.h>
#include <wayland-server.h>

namespace {

//! Reads each selection, as WebOSCoreCompositor does.
class Compositor : public QWaylandCompositor
{
public:
    QStringList received;
    QStringList formats;

protected:
    void retainedSelectionReceived(QMimeData *data) override
    {
        formats = data->formats();
        received.append(QString::fromUtf8(data->data(QStringLiteral("text/plain;charset=utf-8"))));
    }
};

//! Waits for that many selections in an event loop that blocks, which is when
//! the compositor sends what it has for its clients. QTRY_COMPARE does not.
bool waitFor(const Compositor *compositor, int count)
{
    for (int i = 0; i < 250 && compositor->received.size() < count; ++i)
        QTestEventLoop::instance().enterLoopMSecs(20);
    return compositor->received.size() == count;
}

} // namespace

class Ut_ApplicationClipboard : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void testTextCopiedAtOnce();
    void testTheLastCopyCounts();
    void testNothingIsNotCopied();
    void testMoreThanAPipeTakesDoesNotBlock();
    void testTheConnectionIsLost();
    void testAnApplicationThatIsGone();

private:
    Compositor *m_compositor = nullptr;
    wl_client *m_client = nullptr;
    ApplicationClipboard *m_clipboard = nullptr;
};

void Ut_ApplicationClipboard::init()
{
    m_compositor = new Compositor;
    m_compositor->setSocketName(QByteArray("ut-applicationclipboard-") + QByteArray::number(QCoreApplication::applicationPid()));
    m_compositor->setRetainedSelectionEnabled(true);
    m_compositor->create();

    int fd = -1;
    m_client = createInProcessClient(m_compositor, &fd);
    QVERIFY(m_client);
    m_clipboard = new ApplicationClipboard(fd);
}

void Ut_ApplicationClipboard::cleanup()
{
    delete m_clipboard;
    m_clipboard = nullptr;
    QCoreApplication::processEvents();
    delete m_compositor;
    m_compositor = nullptr;
}

// Before the compositor has even answered what there is
void Ut_ApplicationClipboard::testTextCopiedAtOnce()
{
    const QString text = QStringLiteral("Caf\u00e9 \u0422\u0435\u043a\u0441\u0442");
    m_clipboard->copy(text.toUtf8());
    QVERIFY(waitFor(m_compositor, 1));
    QCOMPARE(m_compositor->received, QStringList{text});
    QVERIFY(m_compositor->formats.contains(QStringLiteral("text/plain")));
    QVERIFY(m_compositor->formats.contains(QStringLiteral("UTF8_STRING")));
}

void Ut_ApplicationClipboard::testTheLastCopyCounts()
{
    m_clipboard->copy("one");
    QVERIFY(waitFor(m_compositor, 1));
    m_clipboard->copy("two");
    QVERIFY(waitFor(m_compositor, 2));
    QCOMPARE(m_compositor->received.last(), QStringLiteral("two"));
}

void Ut_ApplicationClipboard::testNothingIsNotCopied()
{
    m_clipboard->copy("one");
    QVERIFY(waitFor(m_compositor, 1));
    m_clipboard->copy(QByteArray());
    QTestEventLoop::instance().enterLoopMSecs(100);
    QCOMPARE(m_compositor->received, QStringList{QStringLiteral("one")});
}

// The other end is read by this same thread
void Ut_ApplicationClipboard::testMoreThanAPipeTakesDoesNotBlock()
{
    // Two bytes a character, so that a cut at 64 KB would show
    const QString text = QString(150 * 1024, QChar(0x00e9));
    m_clipboard->copy(text.toUtf8());
    QVERIFY(waitFor(m_compositor, 1));
    QCOMPARE(m_compositor->received.first().size(), text.size());
    QVERIFY(m_compositor->received.first() == text);
}

// The compositor ended the connection: said, so that another is made
void Ut_ApplicationClipboard::testTheConnectionIsLost()
{
    m_clipboard->copy("one");
    QVERIFY(waitFor(m_compositor, 1));
    QVERIFY(!m_clipboard->lost());
    wl_client_destroy(m_client);
    m_client = nullptr;
    QTRY_VERIFY(m_clipboard->lost());
    m_clipboard->copy("two");
    QTestEventLoop::instance().enterLoopMSecs(100);
    QCOMPARE(m_compositor->received, QStringList{QStringLiteral("one")});
}

void Ut_ApplicationClipboard::testAnApplicationThatIsGone()
{
    m_clipboard->copy("one");
    int ends[2];
    QCOMPARE(::pipe(ends), 0);
    ::close(ends[0]);
    // Without a guard SIGPIPE ends the test here
    m_clipboard->send(ends[1]);
    QVERIFY(waitFor(m_compositor, 1));
}

QTEST_MAIN(Ut_ApplicationClipboard)

#include "ut_applicationclipboard.moc"
