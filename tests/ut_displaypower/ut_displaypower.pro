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

# WebOSCompositorWindow's display power states, as setDisplayState asks for
# them: the names it takes, and a platform without a low-power display mode.

TARGET = ut_displaypower
CONFIG += testcase
QT += testlib gui-private quick waylandcompositor weboscompositor

INCLUDEPATH += \
    $$PWD/../../modules/weboscompositor

SOURCES += \
    ut_displaypower.cpp

target.path = $$WEBOS_INSTALL_TESTSDIR/luna-surfacemanager
INSTALLS += target
