// Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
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

// A text model follows the focus of the surface its field is on. When the
// surface loses the focus the field is suspended, and when the surface has it
// again the field comes back to the input method with what the client had said
// about it - because the client does not ask again. Measured on a Q25: a field
// that was focused when its card went to the card stack showed a caret when the
// card came back, and its keys went past the input method.
//
// The client is not told it has left while suspended: Chromium drops its text
// model on a leave, and with it the field that was to come back.

#include "waylandinputmethod.h"
#include "waylandinputmethodcontext.h"
#include "waylandinputmethodmanager.h"
#include "waylandtextmodel.h"
#include "waylandtextmodelfactory.h"
#include "weboscompositorwindow.h"
#include "webossurface.h"
#include "webossurfaceitem.h"
#include "fakewlclient.h"

#include <QtTest>
#include <QWaylandClient>
#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QtWaylandCompositor/private/qwaylandsurface_p.h>

#include <wayland-server.h>

namespace {

// text_model events
constexpr uint16_t kEnter = 8;
constexpr uint16_t kLeave = 9;
// input_method events
constexpr uint16_t kActivate = 0;
constexpr uint16_t kDeactivate = 1;
constexpr uint16_t kShowPanel = 2;
constexpr uint16_t kHidePanel = 3;
// input_method_context events
constexpr uint16_t kSurroundingText = 0;
constexpr uint16_t kContentType = 2;
constexpr uint16_t kCommitState = 4;

constexpr int kSize = 64;

QWaylandSeat *s_seat = nullptr;
WaylandInputMethod *s_method = nullptr;
//! The input method's client has not come yet, or has gone
bool s_noMethod = false;
//! The shell's keepInputActive: Qt focus moves, the seat's keyboard stays.
bool s_keepKeyboard = false;

//! An input method that is always running: the real one starts it with initctl.
class RunningInputMethod : public WaylandInputMethodManager
{
public:
    using WaylandInputMethodManager::WaylandInputMethodManager;
    //! Until a test has it not started yet
    bool running = true;
    bool requestInputMethod() override { return running; }
};

//! A surface item that moves the seat's keyboard with its Qt focus, as the real
//! one does through its WebOSCoreCompositor, which the test has none of.
class FocusItem : public WebOSSurfaceItem
{
public:
    explicit FocusItem(WebOSSurface *surface)
        : WebOSSurfaceItem(nullptr, surface)
    {
        // The hover asks the compositor about the cursor.
        setAcceptHoverEvents(false);
        setGrabKeyboardFocusOnClick(false);
    }

protected:
    void focusInEvent(QFocusEvent *event) override
    {
        s_seat->setKeyboardFocus(surface());
        QQuickItem::focusInEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        if (!s_keepKeyboard && s_seat->keyboardFocus() == surface())
            s_seat->setKeyboardFocus(nullptr);
        QQuickItem::focusOutEvent(event);
    }
};

//! A client with one surface, shown by an item in the window.
struct App
{
    App(QWaylandCompositor *compositor, QQuickItem *parent, int x)
        : wire(compositor)
        , client(QWaylandClient::fromWlClient(compositor, wire.client()))
    {
        surface = new WebOSSurface;
        surface->initialize(compositor, client, wire.newId(), 4);
        QWaylandSurfacePrivate *d = QWaylandSurfacePrivate::get(surface);
        d->destinationSize = QSize(kSize, kSize);
        d->bufferSize = QSize(kSize, kSize);

        item = new FocusItem(surface);
        item->setSize(QSizeF(kSize, kSize));
        item->setX(x);
        item->setParentItem(parent);
    }

    ~App()
    {
        delete item;
    }

    //! A new text model of this client. Returns its id.
    uint32_t newField(WaylandTextModelFactory *factory)
    {
        const uint32_t id = wire.newId();
        new WaylandTextModel(factory, wire.client(), nullptr, id);
        return id;
    }

    wl_resource *field(uint32_t id) { return wl_client_get_object(wire.client(), id); }

    //! text_model.activate on this client's surface.
    void activate(uint32_t id)
    {
        WaylandTextModel::textModelActivate(wire.client(), field(id), 0, nullptr, surface->resource());
    }

    QList<uint16_t> fieldEvents(uint32_t id) { return wire.events(id); }

    FakeWlClient wire;
    QWaylandClient *client = nullptr;
    WebOSSurface *surface = nullptr;
    FocusItem *item = nullptr;
};

} // namespace

// The real ones find the seat and the input method through a
// WebOSCoreCompositor's displays.
QWaylandSeat *WaylandInputMethod::inputDevice()
{
    return s_seat;
}

// The library does not export the factory, and its fields only ask it for the
// input method of their display.
WaylandTextModelFactory::WaylandTextModelFactory(QWaylandCompositor *compositor, WaylandPrimaryInputMethod *inputMethod)
    : m_inputMethod(inputMethod)
{
    Q_UNUSED(compositor);
}

WaylandTextModelFactory::~WaylandTextModelFactory() = default;

WaylandInputMethod *WaylandTextModelFactory::findInputMethod(int displayId)
{
    Q_UNUSED(displayId);
    return s_noMethod ? nullptr : s_method;
}

// The real one asks the WebOSCoreCompositor for its manager.
void WaylandInputMethod::initialize()
{
    m_inputMethodManager = new RunningInputMethod(this);
}

class Ut_TextModelFocus : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void testFieldComesBackWithItsSurface();
    void testFieldComesBackAsTheClientLeftIt();
    void testFieldAskedForInTheBackgroundStartsWhenFocused();
    void testTouchingAnotherSurfaceKeepsTheField();
    void testFieldAskedForWhileTheKeyboardIsElsewhereStartsWhenItIsBack();
    void testShellTakingTheFocusEndsTheFieldUntilItIsBack();
    void testFieldTheClientEndedStaysEnded();
    void testOnlyTheLastSuspendedFieldComesBack();
    void testFieldReplacedByAnotherStaysOff();
    void testHidingThePanelKeepsTheField();
    void testFieldComesBackAfterAnotherSurfacesField();
    void testFieldActivatedBeforeTheInputMethodRuns();
    void testFieldActivatedBeforeThereIsAnInputMethod();
    void testHeldFieldsOfTwoSurfacesBothComeBack();

private:
    void focus(App *app);
    QList<uint16_t> imeEvents() { return m_ime->events(m_imeId); }

    QWaylandCompositor *m_compositor = nullptr;
    WaylandTextModelFactory *m_factory = nullptr;
    WaylandInputMethod *m_method = nullptr;
    FakeWlClient *m_ime = nullptr;
    uint32_t m_imeId = 0;
    WebOSCompositorWindow *m_window = nullptr;
    App *m_a = nullptr;
    App *m_b = nullptr;
};

void Ut_TextModelFocus::initTestCase()
{
    m_compositor = new QWaylandCompositor;
    m_compositor->setSocketName(QByteArray("ut-textmodelfocus-") + QByteArray::number(QCoreApplication::applicationPid()));
    m_compositor->create();
    s_seat = m_compositor->defaultSeat();

    m_factory = new WaylandTextModelFactory(m_compositor, nullptr);

    m_method = new WaylandInputMethod(m_compositor);
    m_method->WaylandInputMethod::initialize();
    s_method = m_method;

    // The input method's own client, as Maliit is.
    m_ime = new FakeWlClient(m_compositor);
    m_imeId = m_ime->newId();
    m_method->binding(m_ime->client(), m_imeId, [](wl_resource *) {});
    QVERIFY(m_method->handle());
}

void Ut_TextModelFocus::cleanupTestCase()
{
    m_method->setHandle(nullptr);
    delete m_ime;
    m_ime = nullptr;
    delete m_method;
    m_method = s_method = nullptr;
    delete m_factory;
    m_factory = nullptr;
    delete m_compositor;
    m_compositor = nullptr;
    s_seat = nullptr;
}

void Ut_TextModelFocus::init()
{
    m_window = new WebOSCompositorWindow(QString(), QString(), nullptr);
    m_window->setInputDevice(s_seat);
    m_window->resize(2 * kSize, kSize);

    m_a = new App(m_compositor, m_window->contentItem(), 0);
    m_b = new App(m_compositor, m_window->contentItem(), kSize);

    m_window->show();
    m_window->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(m_window));
    // What the input method was sent for the fields of the test before.
    m_ime->clear();
}

void Ut_TextModelFocus::cleanup()
{
    s_noMethod = false;
    s_keepKeyboard = false;
    s_seat->setKeyboardFocus(nullptr);
    // The clients first: their fields go with them.
    delete m_a;
    m_a = nullptr;
    delete m_b;
    m_b = nullptr;
    QCoreApplication::processEvents();
    delete m_window;
    m_window = nullptr;
    QCOMPARE(m_method->active(), false);
}

void Ut_TextModelFocus::focus(App *app)
{
    app->item->forceActiveFocus();
    QVERIFY(app->item->hasActiveFocus());
    QCOMPARE(s_seat->keyboardFocus(), app->surface);
}

void Ut_TextModelFocus::testFieldComesBackWithItsSurface()
{
    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    QCOMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(m_a->fieldEvents(field).count(kEnter), 1);

    focus(m_b);
    QCOMPARE(imeEvents().count(kDeactivate), 1);
    QCOMPARE(m_a->fieldEvents(field).count(kLeave), 0);

    m_ime->clear();
    m_a->wire.clear();
    focus(m_a);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(m_a->fieldEvents(field), QList<uint16_t>{kEnter});
    QVERIFY(m_method->active());
}

void Ut_TextModelFocus::testFieldComesBackAsTheClientLeftIt()
{
    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    WaylandTextModel::textModelSetSurroundingText(m_a->wire.client(), m_a->field(field), "Dear", 4, 4);
    WaylandTextModel::textModelSetContentType(m_a->wire.client(), m_a->field(field), 0x2, 0);
    WaylandTextModel::textModelCommit(m_a->wire.client(), m_a->field(field));
    WaylandTextModel::textModelShowInputPanel(m_a->wire.client(), m_a->field(field));
    QCOMPARE(imeEvents().count(kShowPanel), 1);

    focus(m_b);
    m_ime->clear();
    focus(m_a);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);

    const QList<uint16_t> context = m_ime->serverObjectEvents();
    QVERIFY2(context.contains(kSurroundingText), "the text around the caret was not handed on");
    QVERIFY2(context.contains(kContentType), "the kind of field was not handed on");
    QCOMPARE(context.last(), kCommitState);
    QCOMPARE(imeEvents().count(kShowPanel), 1);
}

void Ut_TextModelFocus::testFieldAskedForInTheBackgroundStartsWhenFocused()
{
    focus(m_b);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    QCOMPARE(m_a->fieldEvents(field), QList<uint16_t>{kLeave});
    QCOMPARE(imeEvents().count(kActivate), 0);

    focus(m_a);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(m_a->fieldEvents(field).count(kEnter), 1);
}

void Ut_TextModelFocus::testTouchingAnotherSurfaceKeepsTheField()
{
    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);

    // A touch on another surface moves only the seat's keyboard; the keys still
    // come to this item, and the input method types them into the field.
    s_seat->setKeyboardFocus(m_b->surface);
    QVERIFY(m_a->item->hasActiveFocus());
    QTest::qWait(50);
    QCOMPARE(imeEvents().count(kDeactivate), 0);
    QCOMPARE(m_a->fieldEvents(field).count(kLeave), 0);
    QVERIFY(m_method->active());
}

void Ut_TextModelFocus::testFieldAskedForWhileTheKeyboardIsElsewhereStartsWhenItIsBack()
{
    focus(m_a);
    s_seat->setKeyboardFocus(m_b->surface);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    QCOMPARE(m_a->fieldEvents(field), QList<uint16_t>{kLeave});

    // A touch on the application's own surface brings the keyboard back.
    s_seat->setKeyboardFocus(m_a->surface);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(m_a->fieldEvents(field).count(kEnter), 1);
}

void Ut_TextModelFocus::testShellTakingTheFocusEndsTheFieldUntilItIsBack()
{
    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);

    // Something of the shell's own, such as the system menu, takes the Qt
    // focus and leaves the application the keyboard.
    s_keepKeyboard = true;
    QQuickItem menu(m_window->contentItem());
    menu.forceActiveFocus();
    QVERIFY(!m_a->item->hasActiveFocus());
    QCOMPARE(s_seat->keyboardFocus(), m_a->surface);
    QCOMPARE(imeEvents().count(kDeactivate), 1);
    QCOMPARE(m_a->fieldEvents(field).count(kLeave), 0);

    m_ime->clear();
    m_a->wire.clear();
    focus(m_a);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(m_a->fieldEvents(field), QList<uint16_t>{kEnter});
}

void Ut_TextModelFocus::testFieldTheClientEndedStaysEnded()
{
    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    QCOMPARE(imeEvents().count(kActivate), 1);

    // text_model.deactivate: the client is done with the field, and it goes.
    WaylandTextModel::textModelDeactivate(m_a->wire.client(), m_a->field(field), nullptr);

    focus(m_b);
    m_ime->clear();
    focus(m_a);
    QTest::qWait(50);
    QCOMPARE(imeEvents().count(kActivate), 0);
}

void Ut_TextModelFocus::testOnlyTheLastSuspendedFieldComesBack()
{
    focus(m_a);
    const uint32_t first = m_a->newField(m_factory);
    m_a->activate(first);
    focus(m_b);

    // A second field asked for while the surface is in the background.
    const uint32_t second = m_a->newField(m_factory);
    m_a->activate(second);

    m_ime->clear();
    m_a->wire.clear();
    focus(m_a);
    QTRY_COMPARE(m_a->fieldEvents(second).count(kEnter), 1);
    QTest::qWait(50);
    QCOMPARE(m_a->fieldEvents(first).count(kEnter), 0);
    QCOMPARE(imeEvents().count(kActivate), 1);
}

void Ut_TextModelFocus::testFieldReplacedByAnotherStaysOff()
{
    focus(m_a);
    const uint32_t first = m_a->newField(m_factory);
    m_a->activate(first);
    const uint32_t second = m_a->newField(m_factory);
    m_a->activate(second);
    QCOMPARE(m_a->fieldEvents(first).count(kLeave), 1);

    focus(m_b);
    m_ime->clear();
    m_a->wire.clear();
    focus(m_a);
    QTRY_COMPARE(m_a->fieldEvents(second).count(kEnter), 1);
    QTest::qWait(50);
    QCOMPARE(m_a->fieldEvents(first).count(kEnter), 0);
    QCOMPARE(imeEvents().count(kActivate), 1);
}

void Ut_TextModelFocus::testHidingThePanelKeepsTheField()
{
    m_method->hidePanel(); // nothing to hide

    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    WaylandTextModel::textModelShowInputPanel(m_a->wire.client(), m_a->field(field));

    m_method->hidePanel();
    QCOMPARE(imeEvents().count(kHidePanel), 1);
    QCOMPARE(imeEvents().count(kDeactivate), 0);
    QCOMPARE(m_a->fieldEvents(field).count(kLeave), 0);
    QVERIFY(m_method->active());

    // It stays away over a change of focus, and comes when the client asks
    focus(m_b);
    m_ime->clear();
    focus(m_a);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(imeEvents().count(kShowPanel), 0);
    WaylandTextModel::textModelShowInputPanel(m_a->wire.client(), m_a->field(field));
    QCOMPARE(imeEvents().count(kShowPanel), 1);
}

void Ut_TextModelFocus::testFieldComesBackAfterAnotherSurfacesField()
{
    focus(m_a);
    const uint32_t fieldA = m_a->newField(m_factory);
    m_a->activate(fieldA);

    // The other application has a field of its own typed in meanwhile.
    focus(m_b);
    const uint32_t fieldB = m_b->newField(m_factory);
    m_b->activate(fieldB);
    QCOMPARE(m_b->fieldEvents(fieldB).count(kEnter), 1);
    QCOMPARE(m_a->fieldEvents(fieldA).count(kLeave), 0);

    // Each comes back with its own surface, and only that one.
    m_ime->clear();
    m_a->wire.clear();
    m_b->wire.clear();
    focus(m_a);
    QTRY_COMPARE(m_a->fieldEvents(fieldA).count(kEnter), 1);
    QTest::qWait(50);
    QCOMPARE(m_b->fieldEvents(fieldB).count(kEnter), 0);
    QCOMPARE(imeEvents().count(kActivate), 1);

    m_ime->clear();
    m_a->wire.clear();
    focus(m_b);
    QTRY_COMPARE(m_b->fieldEvents(fieldB).count(kEnter), 1);
    QTest::qWait(50);
    QCOMPARE(m_a->fieldEvents(fieldA).count(kEnter), 0);
    QCOMPARE(imeEvents().count(kActivate), 1);
}

// The first field after boot, First Use's: the input method is started for it.
// What the application says of the field meanwhile it says once.
void Ut_TextModelFocus::testFieldActivatedBeforeTheInputMethodRuns()
{
    auto *manager = static_cast<RunningInputMethod *>(m_method->inputMethodManager());
    manager->running = false;

    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    WaylandTextModel::textModelSetContentType(m_a->wire.client(), m_a->field(field), 0, 5);
    WaylandTextModel::textModelSetSurroundingText(m_a->wire.client(), m_a->field(field), "ab", 2, 2);
    WaylandTextModel::textModelShowInputPanel(m_a->wire.client(), m_a->field(field));
    QCOMPARE(imeEvents(), QList<uint16_t>{});

    manager->running = true;
    manager->onInputMethodAvaliable(true);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    manager->onInputMethodAvaliable(false);
    QCOMPARE(imeEvents().count(kShowPanel), 1);
    const QList<uint16_t> context = m_ime->serverObjectEvents();
    QVERIFY(context.contains(kContentType));
    QVERIFY(context.contains(kSurroundingText));
    QCOMPARE(m_a->fieldEvents(field).count(kEnter), 1);
}

// Earlier still: the input method's client is not even there. Seen on a Pixel
// 6a with First Use's first field and maliit-server stopped: the keyboard only
// came with a second tap.
void Ut_TextModelFocus::testFieldActivatedBeforeThereIsAnInputMethod()
{
    s_noMethod = true;
    focus(m_a);
    const uint32_t field = m_a->newField(m_factory);
    m_a->activate(field);
    WaylandTextModel::textModelSetContentType(m_a->wire.client(), m_a->field(field), 0, 5);
    WaylandTextModel::textModelShowInputPanel(m_a->wire.client(), m_a->field(field));
    QTest::qWait(50);
    QCOMPARE(imeEvents(), QList<uint16_t>{});
    QCOMPARE(m_a->fieldEvents(field).count(kEnter), 0);
    // Not told that it is off either: a Qt application then ends the field
    QCOMPARE(m_a->fieldEvents(field).count(kLeave), 0);

    s_noMethod = false;
    WaylandTextModel::inputMethodArrived();
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(imeEvents().count(kShowPanel), 1);
    QVERIFY(m_ime->serverObjectEvents().contains(kContentType));
    QCOMPARE(m_a->fieldEvents(field).count(kEnter), 1);

    // And not while its surface is in the background
    focus(m_b);
    s_noMethod = true;
    focus(m_a);
    const uint32_t second = m_a->newField(m_factory);
    m_a->activate(second);
    focus(m_b);
    m_ime->clear();
    s_noMethod = false;
    WaylandTextModel::inputMethodArrived();
    QTest::qWait(50);
    QCOMPARE(imeEvents().count(kActivate), 0);
    focus(m_a);
    QTRY_COMPARE(imeEvents().count(kActivate), 1);
    QCOMPARE(m_a->fieldEvents(second).count(kEnter), 1);
}

// Two applications' fields held while there is no input method: each waits for
// its own surface, and neither takes the other's place.
void Ut_TextModelFocus::testHeldFieldsOfTwoSurfacesBothComeBack()
{
    s_noMethod = true;
    focus(m_a);
    const uint32_t fieldA = m_a->newField(m_factory);
    m_a->activate(fieldA);
    focus(m_b);
    const uint32_t fieldB = m_b->newField(m_factory);
    m_b->activate(fieldB);

    s_noMethod = false;
    WaylandTextModel::inputMethodArrived();
    QTRY_COMPARE(m_b->fieldEvents(fieldB).count(kEnter), 1);
    QTest::qWait(50);
    QCOMPARE(m_a->fieldEvents(fieldA).count(kEnter), 0);

    focus(m_a);
    QTRY_COMPARE(m_a->fieldEvents(fieldA).count(kEnter), 1);
}

QTEST_MAIN(Ut_TextModelFocus)

#include "ut_textmodelfocus.moc"
