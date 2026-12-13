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

// setDisplayState turns the panel on or off, or puts it into a low-power
// mode for the display manager's glance: "doze" (QPlatformScreen's Standby,
// HWC2 DOZE on Halium) or "dozeSuspend" (Suspend, DOZE_SUSPEND). A platform
// that has no such mode leaves the panel as it was, and the window says so
// instead of claiming the state. These tests run on the offscreen platform,
// which is such a platform: its screen keeps no power state.

#include "weboscompositorwindow.h"

#include <QtTest>
#include <QSignalSpy>

class Ut_DisplayPower : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void testStartsOn();
    void testOffAndOnAreApplied();
    void testAStateAlreadyInPlaceIsApplied();
    void testUnknownStatesAreRefused_data();
    void testUnknownStatesAreRefused();
    void testDozeWithoutTheModeIsUnsupported_data();
    void testDozeWithoutTheModeIsUnsupported();
    void testSetDisplayPowerStillWorks();

private:
    WebOSCompositorWindow *m_window = nullptr;
};

void Ut_DisplayPower::init()
{
    m_window = new WebOSCompositorWindow(QString(), QString(), nullptr);
    QVERIFY(m_window->screen());
}

void Ut_DisplayPower::cleanup()
{
    delete m_window;
    m_window = nullptr;
}

void Ut_DisplayPower::testStartsOn()
{
    QCOMPARE(m_window->displayPowerState(), QStringLiteral("on"));
    QVERIFY(m_window->displayPowerOn());
}

void Ut_DisplayPower::testOffAndOnAreApplied()
{
    QSignalSpy state(m_window, &WebOSCompositorWindow::displayPowerStateChanged);
    QSignalSpy on(m_window, &WebOSCompositorWindow::displayPowerOnChanged);

    QCOMPARE(m_window->setDisplayPowerState(QStringLiteral("off")), int(WebOSCompositorWindow::DisplayPowerApplied));
    QCOMPARE(m_window->displayPowerState(), QStringLiteral("off"));
    QVERIFY(!m_window->displayPowerOn());
    QCOMPARE(state.count(), 1);
    QCOMPARE(on.count(), 1);

    QCOMPARE(m_window->setDisplayPowerState(QStringLiteral("on")), int(WebOSCompositorWindow::DisplayPowerApplied));
    QCOMPARE(m_window->displayPowerState(), QStringLiteral("on"));
    QVERIFY(m_window->displayPowerOn());
    QCOMPARE(state.count(), 2);
    QCOMPARE(on.count(), 2);
}

void Ut_DisplayPower::testAStateAlreadyInPlaceIsApplied()
{
    QSignalSpy state(m_window, &WebOSCompositorWindow::displayPowerStateChanged);
    QCOMPARE(m_window->setDisplayPowerState(QStringLiteral("on")), int(WebOSCompositorWindow::DisplayPowerApplied));
    QCOMPARE(state.count(), 0);
}

void Ut_DisplayPower::testUnknownStatesAreRefused_data()
{
    QTest::addColumn<QString>("state");
    QTest::newRow("empty") << QString();
    QTest::newRow("unknown") << QStringLiteral("bogus");
    QTest::newRow("case") << QStringLiteral("Doze");
    QTest::newRow("Qt's name") << QStringLiteral("standby");
}

void Ut_DisplayPower::testUnknownStatesAreRefused()
{
    QFETCH(QString, state);
    QSignalSpy changed(m_window, &WebOSCompositorWindow::displayPowerStateChanged);

    QCOMPARE(m_window->setDisplayPowerState(state), int(WebOSCompositorWindow::DisplayPowerInvalidState));
    QCOMPARE(m_window->displayPowerState(), QStringLiteral("on"));
    QCOMPARE(changed.count(), 0);
}

void Ut_DisplayPower::testDozeWithoutTheModeIsUnsupported_data()
{
    QTest::addColumn<QString>("from");
    QTest::addColumn<QString>("state");
    QTest::newRow("doze from on") << QStringLiteral("on") << QStringLiteral("doze");
    QTest::newRow("dozeSuspend from on") << QStringLiteral("on") << QStringLiteral("dozeSuspend");
    QTest::newRow("doze from off") << QStringLiteral("off") << QStringLiteral("doze");
    QTest::newRow("dozeSuspend from off") << QStringLiteral("off") << QStringLiteral("dozeSuspend");
}

void Ut_DisplayPower::testDozeWithoutTheModeIsUnsupported()
{
    QFETCH(QString, from);
    QFETCH(QString, state);
    QCOMPARE(m_window->setDisplayPowerState(from), int(WebOSCompositorWindow::DisplayPowerApplied));

    QSignalSpy changed(m_window, &WebOSCompositorWindow::displayPowerStateChanged);
    QSignalSpy on(m_window, &WebOSCompositorWindow::displayPowerOnChanged);

    QCOMPARE(m_window->setDisplayPowerState(state), int(WebOSCompositorWindow::DisplayPowerUnsupported));
    QCOMPARE(m_window->displayPowerState(), from);
    QCOMPARE(m_window->displayPowerOn(), from == QLatin1String("on"));
    QCOMPARE(changed.count(), 0);
    QCOMPARE(on.count(), 0);
}

// The older entry point, still used for on and off.
void Ut_DisplayPower::testSetDisplayPowerStillWorks()
{
    QVERIFY(m_window->setDisplayPower(false));
    QCOMPARE(m_window->displayPowerState(), QStringLiteral("off"));
    QVERIFY(m_window->setDisplayPower(true));
    QCOMPARE(m_window->displayPowerState(), QStringLiteral("on"));
}

QTEST_MAIN(Ut_DisplayPower)

#include "ut_displaypower.moc"
