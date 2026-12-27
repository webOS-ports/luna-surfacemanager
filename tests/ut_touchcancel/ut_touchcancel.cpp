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

// A WebOSSurfaceItem that loses a finger before it is lifted - hidden under
// it, or its surface changed or gone - has to tell the client the touch is
// over. Without wl_touch.cancel a Qt client holds the point as pressed for
// good and takes every later tap for a second finger: none of its windows
// reacts to a tap again. These tests put real touches through a
// WebOSCompositorWindow, as eglfs delivers them, and read the wl_touch
// events off the client's wire.
//
// Nor may it hear of a finger landing twice: Qt Quick hands an item the same
// event again when a finger lands beside one that is held and something lies
// under the item (meta-webos-ports issue 874).

#include "webossurface.h"
#include "webossurfaceitem.h"
#include "weboscompositorwindow.h"
#include "fakewlclient.h"

#include <QtTest>
#include <QPointingDevice>
#include <QWaylandClient>
#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandTouch>
#include <QtWaylandCompositor/private/qwaylandsurface_p.h>

#include <wayland-server.h>

namespace {

// wl_touch events.
constexpr uint16_t kDown = 0;
constexpr uint16_t kUp = 1;
constexpr uint16_t kCancel = 4;

//! The item, its surface and the window are all this big.
constexpr int kSize = 64;
constexpr QPoint kOnTheItem(20, 20);
constexpr QPoint kBesideIt(44, 44);

//! A client with a surface and a wl_touch, nothing behind them.
struct TouchClient
{
    explicit TouchClient(QWaylandCompositor *compositor)
        : wire(compositor)
        , client(QWaylandClient::fromWlClient(compositor, wire.client()))
    {
        surface = new WebOSSurface;
        surface->initialize(compositor, client, wire.newId(), 4);

        // What the surface's first commit would have set: the item takes the
        // touches its surface's input region holds.
        QWaylandSurfacePrivate *d = QWaylandSurfacePrivate::get(surface);
        d->inputRegion = QRegion(0, 0, kSize, kSize);
        d->destinationSize = QSize(kSize, kSize);
        d->bufferSize = QSize(kSize, kSize);

        touch = wire.newId();
        compositor->defaultSeat()->touch()->addClient(client, touch, 1);
    }

    QList<uint16_t> touchEvents() { return wire.events(touch); }

    FakeWlClient wire;
    QWaylandClient *client = nullptr;
    WebOSSurface *surface = nullptr;
    uint32_t touch = 0;
};

} // namespace

class Ut_TouchCancel : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void testALiftedFingerIsNotCancelled();
    void testHiddenUnderAFingerCancels();
    void testTheNextTapAfterACancelArrives();
    void testSurfaceReplacedUnderAFingerCancelsItsClient();
    void testSurfaceDestroyedUnderAFingerCancels();
    void testItemDeletedUnderAFingerCancels();
    void testASecondFingerLandsOnce();
    void testAFingerLandingAsAnotherLiftsIsSentOnce();
    void testASecondFingerOnAnotherSurfaceLandsOnce();
    void testASecondFingerCanTapAgain();
    void testAFingerLandsAgainAfterALostRelease();

private:
    //! Something under the surface that takes the mouse, as a MouseArea does.
    void putAMouseItemUnder()
    {
        auto *under = new QQuickItem(m_window->contentItem());
        under->setAcceptedMouseButtons(Qt::LeftButton);
        under->setSize(QSizeF(kSize, kSize));
        under->setZ(-1);
    }
    QTest::QTouchEventSequence touch() { return QTest::touchEvent(m_window, m_device); }
    void press() { QTest::touchEvent(m_window, m_device).press(0, kOnTheItem, m_window); }
    void release() { QTest::touchEvent(m_window, m_device).release(0, kOnTheItem, m_window); }

    QWaylandCompositor *m_compositor = nullptr;
    QPointingDevice *m_device = nullptr;
    WebOSCompositorWindow *m_window = nullptr;
    TouchClient *m_client = nullptr;
    WebOSSurfaceItem *m_item = nullptr;
};

void Ut_TouchCancel::initTestCase()
{
    m_compositor = new QWaylandCompositor;
    m_compositor->setSocketName(QByteArray("ut-touchcancel-") + QByteArray::number(QCoreApplication::applicationPid()));
    m_compositor->create();
    QVERIFY(m_compositor->defaultSeat()->touch());

    m_device = QTest::createTouchDevice();
}

void Ut_TouchCancel::cleanupTestCase()
{
    delete m_compositor;
    m_compositor = nullptr;
}

void Ut_TouchCancel::init()
{
    m_window = new WebOSCompositorWindow(QString(), QString(), nullptr);
    m_window->setInputDevice(m_compositor->defaultSeat());
    m_window->resize(kSize, kSize);

    m_client = new TouchClient(m_compositor);

    // No WebOSCoreCompositor: nothing on the touch path asks it anything,
    // but the hover Qt Quick makes of a touch asks it about the cursor.
    m_item = new WebOSSurfaceItem(nullptr, m_client->surface);
    m_item->setGrabKeyboardFocusOnClick(false);
    m_item->setAcceptHoverEvents(false);
    m_item->setSize(QSizeF(kSize, kSize));
    m_item->setParentItem(m_window->contentItem());

    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    m_client->wire.clear();
}

void Ut_TouchCancel::cleanup()
{
    delete m_item;
    m_item = nullptr;
    delete m_window;
    m_window = nullptr;
    delete m_client;
    m_client = nullptr;
}

void Ut_TouchCancel::testALiftedFingerIsNotCancelled()
{
    press();
    release();
    m_item->setVisible(false);

    const QList<uint16_t> events = m_client->touchEvents();
    QVERIFY2(events.contains(kDown), "the touch did not reach the client");
    QVERIFY(events.contains(kUp));
    QVERIFY2(!events.contains(kCancel), "a touch that ended was cancelled");
}

// An alert taken down under the finger (hammerhead, 5 Dec 2026).
void Ut_TouchCancel::testHiddenUnderAFingerCancels()
{
    press();
    m_item->setVisible(false);
    release();

    const QList<uint16_t> events = m_client->touchEvents();
    QVERIFY2(events.contains(kDown), "the touch did not reach the client");
    QCOMPARE(events.count(kCancel), 1);
    QVERIFY(!events.contains(kUp));
}

void Ut_TouchCancel::testTheNextTapAfterACancelArrives()
{
    press();
    m_item->setVisible(false);
    release();
    m_item->setVisible(true);
    m_client->wire.clear();

    press();
    release();
    m_item->setVisible(false);

    QCOMPARE(m_client->touchEvents().count(kDown), 1);
    QCOMPARE(m_client->touchEvents().count(kUp), 1);
    QVERIFY2(!m_client->touchEvents().contains(kCancel), "the earlier touch was cancelled again");
}

void Ut_TouchCancel::testSurfaceReplacedUnderAFingerCancelsItsClient()
{
    TouchClient other(m_compositor);
    press();
    m_item->setSurface(other.surface);

    QCOMPARE(m_client->touchEvents().count(kCancel), 1);
    QVERIFY2(other.touchEvents().isEmpty(), "the new surface's client heard of a touch it never had");

    m_item->setSurface(m_client->surface);
}

// The surface goes before the item: the cancel cannot ask it for its client.
void Ut_TouchCancel::testSurfaceDestroyedUnderAFingerCancels()
{
    press();
    wl_resource_destroy(m_client->surface->resource());
    QVERIFY(!m_item->surface());

    QCOMPARE(m_client->touchEvents().count(kCancel), 1);
    release();
}

// As WebOSCoreCompositor deletes the item of a surface that went.
void Ut_TouchCancel::testItemDeletedUnderAFingerCancels()
{
    press();
    delete m_item;
    m_item = nullptr;

    QCOMPARE(m_client->touchEvents().count(kCancel), 1);
    release();
}

void Ut_TouchCancel::testASecondFingerLandsOnce()
{
    putAMouseItemUnder();
    press();
    m_client->wire.clear();

    touch().stationary(0).press(1, kBesideIt, m_window);
    QCOMPARE(m_client->touchEvents().count(kDown), 1);

    touch().release(0, kOnTheItem, m_window).stationary(1);
    touch().release(1, kBesideIt, m_window);
    QCOMPARE(m_client->touchEvents().count(kDown), 1);
    QCOMPARE(m_client->touchEvents().count(kUp), 2);
}

void Ut_TouchCancel::testAFingerLandingAsAnotherLiftsIsSentOnce()
{
    putAMouseItemUnder();
    press();
    m_client->wire.clear();

    touch().release(0, kOnTheItem, m_window).press(1, kBesideIt, m_window);
    QCOMPARE(m_client->touchEvents().count(kDown), 1);
    QCOMPARE(m_client->touchEvents().count(kUp), 1);

    touch().release(1, kBesideIt, m_window);
    QCOMPARE(m_client->touchEvents().count(kUp), 2);
}

// The finger is the first on that surface, so its item gets a TouchBegin.
void Ut_TouchCancel::testASecondFingerOnAnotherSurfaceLandsOnce()
{
    putAMouseItemUnder();
    TouchClient other(m_compositor);
    WebOSSurfaceItem otherItem(nullptr, other.surface);
    otherItem.setGrabKeyboardFocusOnClick(false);
    otherItem.setAcceptHoverEvents(false);
    otherItem.setPosition(QPointF(kSize / 2, kSize / 2));
    otherItem.setSize(QSizeF(kSize / 2, kSize / 2));
    otherItem.setParentItem(m_window->contentItem());
    press();
    other.wire.clear();

    touch().stationary(0).press(1, kBesideIt, m_window);
    QCOMPARE(other.touchEvents().count(kDown), 1);

    touch().release(0, kOnTheItem, m_window).release(1, kBesideIt, m_window);
    QCOMPARE(other.touchEvents().count(kUp), 1);
    QCOMPARE(m_client->touchEvents().count(kDown), 1);
    QCOMPARE(m_client->touchEvents().count(kUp), 1);
}

// A quick second tap is not mistaken for the first one sent again.
void Ut_TouchCancel::testASecondFingerCanTapAgain()
{
    putAMouseItemUnder();
    press();
    m_client->wire.clear();

    for (int i = 0; i < 3; ++i) {
        touch().stationary(0).press(1, kBesideIt, m_window);
        touch().stationary(0).release(1, kBesideIt, m_window);
    }
    QCOMPARE(m_client->touchEvents().count(kDown), 3);
    QCOMPARE(m_client->touchEvents().count(kUp), 3);
    release();
}

// The same id, but a later press: not the first one sent again.
void Ut_TouchCancel::testAFingerLandsAgainAfterALostRelease()
{
    press();
    QTest::qWait(20);
    press();
    QCOMPARE(m_client->touchEvents().count(kDown), 2);
    release();
}

QTEST_MAIN(Ut_TouchCancel)

#include "ut_touchcancel.moc"
