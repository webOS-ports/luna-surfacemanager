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

// The shell's own text fields are typed in with the input method that the
// applications use: what it sends arrives in the item, and it is told what the
// item holds.

#include "inputmethodbridge.h"
#include "waylandinputmethod.h"
#include "waylandinputmethodcontext.h"
#include "waylandinputmethodmanager.h"
#include "waylandtextmodel.h"
#include "waylandtextmodelfactory.h"
#include "fakewlclient.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>
#include <QWaylandCompositor>

#include <wayland-input-method-server-protocol.h>
#include <wayland-server.h>

namespace {

// input_method events
constexpr uint16_t kActivate = 0;
constexpr uint16_t kDeactivate = 1;
constexpr uint16_t kShowPanel = 2;
// input_method_context events
constexpr uint16_t kSurroundingText = 0;
constexpr uint16_t kContentType = 2;

constexpr uint32_t kBackspace = 0xff08;
constexpr uint32_t kLeft = 0xff51;

//! An input method that is always running: the real one starts it with initctl.
class RunningInputMethod : public WaylandInputMethodManager
{
public:
    using WaylandInputMethodManager::WaylandInputMethodManager;
    //! Until a test has it not started yet
    bool running = true;
    bool requestInputMethod() override { return running; }
};

//! The input method's current context, as its client holds it.
wl_resource *contextOf(wl_client *client)
{
    wl_resource *found = nullptr;
    wl_client_for_each_resource(client, [](wl_resource *resource, void *data) {
        if (!qstrcmp(wl_resource_get_class(resource), input_method_context_interface.name))
            *static_cast<wl_resource **>(data) = resource;
        return WL_ITERATOR_CONTINUE;
    }, &found);
    return found;
}

} // namespace

// The real ones need a WebOSCoreCompositor.
QWaylandSeat *WaylandInputMethod::inputDevice()
{
    return m_compositor->defaultSeat();
}

void WaylandInputMethod::initialize()
{
    m_inputMethodManager = new RunningInputMethod(this);
}

WaylandInputMethod *WaylandTextModelFactory::findInputMethod(int displayId)
{
    Q_UNUSED(displayId);
    return nullptr;
}

class Ut_InputMethodBridge : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void testTyping();
    void testAWordBeingTypedStays();
    void testKeys();
    void testDeletingAroundTheCursor();
    void testTheInputMethodIsTold();
    void testTheInputMethodGoesToAnotherField();
    void testTheFieldGoesAway();
    void testNotAllowed();
    void testTwice();
    void testTheInputMethodIsNotRunningYet();
    void testModifiers();

private:
    QString text() const { return m_field->property("text").toString(); }
    QList<uint16_t> imeEvents() { return m_ime->events(m_imeId); }
    wl_resource *context() { return contextOf(m_ime->client()); }
    void press(uint32_t sym)
    {
        WaylandInputMethodContext::keySym(m_ime->client(), context(), 0, 0, sym, 1, 0);
        WaylandInputMethodContext::keySym(m_ime->client(), context(), 0, 0, sym, 0, 0);
    }

    QWaylandCompositor *m_compositor = nullptr;
    WaylandInputMethod *m_method = nullptr;
    FakeWlClient *m_ime = nullptr;
    uint32_t m_imeId = 0;
    QQmlEngine m_engine;
    QQuickWindow *m_window = nullptr;
    QQuickItem *m_field = nullptr;
    InputMethodBridge *m_keyboard = nullptr;
};

void Ut_InputMethodBridge::initTestCase()
{
    m_compositor = new QWaylandCompositor;
    m_compositor->setSocketName(QByteArray("ut-inputmethodbridge-") + QByteArray::number(QCoreApplication::applicationPid()));
    m_compositor->create();

    m_method = new WaylandInputMethod(m_compositor);
    m_method->WaylandInputMethod::initialize();

    // The input method's own client, as Maliit is.
    m_ime = new FakeWlClient(m_compositor);
    m_imeId = m_ime->newId();
    m_method->binding(m_ime->client(), m_imeId, [](wl_resource *) {});
    QVERIFY(m_method->handle());
}

void Ut_InputMethodBridge::cleanupTestCase()
{
    m_method->setHandle(nullptr);
    delete m_ime;
    m_ime = nullptr;
    delete m_method;
    m_method = nullptr;
    delete m_compositor;
    m_compositor = nullptr;
}

void Ut_InputMethodBridge::init()
{
    m_window = new QQuickWindow;
    QQmlComponent component(&m_engine);
    component.setData("import QtQuick\nTextInput { width: 200; height: 20; text: \"ab\"; cursorPosition: 2 }", QUrl());
    m_field = qobject_cast<QQuickItem *>(component.create());
    QVERIFY2(m_field, qPrintable(component.errorString()));
    m_field->setParentItem(m_window->contentItem());
    m_window->show();
    m_window->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(m_window));
    m_field->forceActiveFocus();

    m_keyboard = new InputMethodBridge;
    m_keyboard->setInputMethod(m_method);
    m_keyboard->setField(m_field);
    m_ime->clear();
}

void Ut_InputMethodBridge::cleanup()
{
    delete m_keyboard;
    m_keyboard = nullptr;
    delete m_field;
    m_field = nullptr;
    delete m_window;
    m_window = nullptr;
    m_method->setAllowed(true);
    // As the input method does with a context that has ended.
    while (wl_resource *old = context())
        wl_resource_destroy(old);
    QCOMPARE(m_method->active(), false);
}

void Ut_InputMethodBridge::testTyping()
{
    m_keyboard->setActive(true);
    QVERIFY(m_keyboard->active());
    QVERIFY(m_method->active());
    QCOMPARE(imeEvents(), (QList<uint16_t>{kActivate, kShowPanel}));

    WaylandInputMethodContext::commitString(m_ime->client(), context(), 0, "\u00e9 ");
    QCOMPARE(text(), QStringLiteral("ab\u00e9 "));

    m_keyboard->setActive(false);
    QVERIFY(!m_method->active());
    QCOMPARE(imeEvents().last(), kDeactivate);
}

void Ut_InputMethodBridge::testAWordBeingTypedStays()
{
    m_keyboard->setActive(true);
    WaylandInputMethodContext::preEditCursor(m_ime->client(), context(), 0, 2);
    WaylandInputMethodContext::preEditString(m_ime->client(), context(), 0, "cd", "cd");
    QCOMPARE(text(), QStringLiteral("ab"));
    QCOMPARE(m_field->property("preeditText").toString(), QStringLiteral("cd"));
    m_keyboard->setActive(false);
    QCOMPARE(text(), QStringLiteral("abcd"));
}

void Ut_InputMethodBridge::testKeys()
{
    m_keyboard->setActive(true);
    press('c');
    QCOMPARE(text(), QStringLiteral("abc"));
    press(0x01000000 + 0x20ac);
    QCOMPARE(text(), QStringLiteral("abc\u20ac"));
    press(kBackspace);
    press(kBackspace);
    QCOMPARE(text(), QStringLiteral("ab"));
    // By their older names too: EuroSign, Cyrillic_a, KP_7
    press(0x20ac);
    press(0x6c1);
    press(0xffb7);
    QCOMPARE(text(), QStringLiteral("ab\u20ac\u04307"));
}

void Ut_InputMethodBridge::testDeletingAroundTheCursor()
{
    m_keyboard->setActive(true);
    WaylandInputMethodContext::deleteSurroundingText(m_ime->client(), context(), 0, -1, 1);
    QCOMPARE(text(), QStringLiteral("a"));
}

void Ut_InputMethodBridge::testTheInputMethodIsTold()
{
    m_keyboard->setProperty("contentPurpose", 5);
    m_keyboard->setActive(true);
    QList<uint16_t> events = m_ime->serverObjectEvents();
    QVERIFY(events.contains(kSurroundingText));
    QVERIFY(events.contains(kContentType));

    m_ime->clear();
    WaylandInputMethodContext::commitString(m_ime->client(), context(), 0, "c");
    QCOMPARE(m_ime->serverObjectEvents(), QList<uint16_t>{kSurroundingText});
}

void Ut_InputMethodBridge::testTheInputMethodGoesToAnotherField()
{
    m_keyboard->setActive(true);
    QSignalSpy lost(m_keyboard, &InputMethodBridge::lost);

    InputMethodBridge other;
    other.setInputMethod(m_method);
    other.setField(m_field);
    other.setActive(true);
    QCOMPARE(lost.count(), 1);
    QVERIFY(!m_keyboard->active());
    QVERIFY(other.active());
    QVERIFY(m_method->active());
}

void Ut_InputMethodBridge::testTheFieldGoesAway()
{
    m_keyboard->setActive(true);
    delete m_field;
    m_field = nullptr;
    WaylandInputMethodContext::commitString(m_ime->client(), context(), 0, "c");
    press(kBackspace);
    m_keyboard->setActive(false);
    QVERIFY(!m_method->active());
}

void Ut_InputMethodBridge::testNotAllowed()
{
    m_method->setAllowed(false);
    m_keyboard->setActive(true);
    QVERIFY(!m_keyboard->active());
    QVERIFY(!m_method->active());

    // Still wanted when it is allowed again: nobody sets it a second time
    QSignalSpy changed(m_keyboard, &InputMethodBridge::activeChanged);
    m_method->setAllowed(true);
    QVERIFY(m_keyboard->active());
    QVERIFY(m_method->active());
    QCOMPARE(changed.count(), 1);

    // Not when it has been given up meanwhile
    m_keyboard->setActive(false);
    m_method->setAllowed(false);
    m_method->setAllowed(true);
    QVERIFY(!m_keyboard->active());
}

// The first field after boot: the input method is started for it, and is told
// of the field when it is there
void Ut_InputMethodBridge::testTheInputMethodIsNotRunningYet()
{
    auto *manager = static_cast<RunningInputMethod *>(m_method->inputMethodManager());
    manager->running = false;
    m_keyboard->setProperty("contentPurpose", 5);
    m_keyboard->setActive(true);
    QVERIFY(m_keyboard->active());
    QCOMPARE(imeEvents(), QList<uint16_t>{});

    manager->running = true;
    manager->onInputMethodAvaliable(true);
    QTRY_COMPARE(imeEvents(), (QList<uint16_t>{kActivate, kShowPanel}));
    const QList<uint16_t> events = m_ime->serverObjectEvents();
    QVERIFY(events.contains(kSurroundingText));
    QVERIFY(events.contains(kContentType));
    manager->onInputMethodAvaliable(false);

    WaylandInputMethodContext::commitString(m_ime->client(), context(), 0, "c");
    QCOMPARE(text(), QStringLiteral("abc"));
}

void Ut_InputMethodBridge::testModifiers()
{
    m_keyboard->setActive(true);
    // As Maliit names them
    const char names[] = "Shift\0Control\0Mod1\0Mod4\0Mod2";
    wl_array map;
    wl_array_init(&map);
    memcpy(wl_array_add(&map, sizeof(names)), names, sizeof(names));
    WaylandInputMethodContext::modifiersMap(m_ime->client(), context(), &map);
    wl_array_release(&map);

    WaylandInputMethodContext::keySym(m_ime->client(), context(), 0, 0, kLeft, 1, 1);
    WaylandInputMethodContext::keySym(m_ime->client(), context(), 0, 0, kLeft, 0, 1);
    QCOMPARE(m_field->property("selectedText").toString(), QStringLiteral("b"));
    // NumLock is nothing to a text field
    WaylandInputMethodContext::keySym(m_ime->client(), context(), 0, 0, kLeft, 1, 16);
    QCOMPARE(m_field->property("selectedText").toString(), QString());
    QCOMPARE(m_field->property("cursorPosition").toInt(), 1);
}

void Ut_InputMethodBridge::testTwice()
{
    m_keyboard->setActive(true);
    m_keyboard->setActive(false);
    m_ime->clear();
    m_keyboard->setActive(true);
    QVERIFY(m_method->active());
    WaylandInputMethodContext::commitString(m_ime->client(), context(), 0, "c");
    QCOMPARE(text(), QStringLiteral("abc"));
}

QTEST_MAIN(Ut_InputMethodBridge)

#include "ut_inputmethodbridge.moc"
