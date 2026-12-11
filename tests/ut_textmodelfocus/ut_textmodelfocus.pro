# Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# SPDX-License-Identifier: Apache-2.0

# WaylandTextModel following its surface's focus, with the real context, on a
# plain QWaylandCompositor.
#
# The text model's and the context's sources are built in, not taken from the
# library: the test stands in for the few calls that would need a
# WebOSCoreCompositor, and the library binds its own calls to its own
# functions (-Bsymbolic-functions), so only code built here sees the stand-ins.

TARGET = ut_textmodelfocus
CONFIG += testcase
QT += testlib gui-private quick waylandcompositor waylandcompositor-private weboscompositor

INCLUDEPATH += \
    $$PWD/.. \
    $$PWD/../../modules/weboscompositor \
    $$PWD/../../modules/weboscompositor/input

CONFIG += link_pkgconfig
PKGCONFIG += wayland-webos-server

LIBS += -lwayland-server

SOURCES += \
    ut_textmodelfocus.cpp \
    ../../modules/weboscompositor/webossurface.cpp \
    ../../modules/weboscompositor/input/waylandtextmodel.cpp \
    ../../modules/weboscompositor/input/waylandinputmethodcontext.cpp \
    ../../modules/weboscompositor/input/waylandinputpanel.cpp \
    ../../modules/weboscompositor/input/inputpanelrectfollower.cpp

HEADERS += \
    ../fakewlclient.h \
    ../../modules/weboscompositor/webossurface.h \
    ../../modules/weboscompositor/input/waylandtextmodel.h \
    ../../modules/weboscompositor/input/waylandinputmethodcontext.h \
    ../../modules/weboscompositor/input/waylandinputpanel.h \
    ../../modules/weboscompositor/input/inputpanelrectfollower.h

target.path = $$WEBOS_INSTALL_TESTSDIR/luna-surfacemanager
INSTALLS += target
