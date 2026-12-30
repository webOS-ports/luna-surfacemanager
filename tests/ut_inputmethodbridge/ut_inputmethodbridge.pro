# Copyright (c) 2026 Alan Morford <alan-morford@users.noreply.github.com>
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

# InputMethodBridge typing in a text field of the shell's own, with the real text
# model and context, on a plain QWaylandCompositor.
#
# The sources are built in for the reason given in ut_textmodelfocus.pro.

TARGET = ut_inputmethodbridge
CONFIG += testcase
QT += testlib gui-private quick waylandcompositor waylandcompositor-private weboscompositor

INCLUDEPATH += \
    $$PWD/.. \
    $$PWD/../../modules/weboscompositor \
    $$PWD/../../modules/weboscompositor/input

CONFIG += link_pkgconfig
PKGCONFIG += wayland-webos-server

LIBS += -lwayland-server -lxkbcommon

SOURCES += \
    ut_inputmethodbridge.cpp \
    ../../modules/weboscompositor/compositorclient.cpp \
    ../../modules/weboscompositor/webossurface.cpp \
    ../../modules/weboscompositor/input/inputmethodbridge.cpp \
    ../../modules/weboscompositor/input/waylandtextmodel.cpp \
    ../../modules/weboscompositor/input/waylandinputmethodcontext.cpp \
    ../../modules/weboscompositor/input/waylandinputpanel.cpp \
    ../../modules/weboscompositor/input/inputpanelrectfollower.cpp

HEADERS += \
    ../fakewlclient.h \
    ../../modules/weboscompositor/compositorclient.h \
    ../../modules/weboscompositor/webossurface.h \
    ../../modules/weboscompositor/input/inputmethodbridge.h \
    ../../modules/weboscompositor/input/waylandtextmodel.h \
    ../../modules/weboscompositor/input/waylandinputmethodcontext.h \
    ../../modules/weboscompositor/input/waylandinputpanel.h \
    ../../modules/weboscompositor/input/inputpanelrectfollower.h

target.path = $$WEBOS_INSTALL_TESTSDIR/luna-surfacemanager
INSTALLS += target
