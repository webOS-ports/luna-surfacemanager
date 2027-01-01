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

#include "compositorclient.h"

#include <QWaylandCompositor>

#include <wayland-server.h>

#include <sys/socket.h>
#include <unistd.h>

wl_client *createInProcessClient(QWaylandCompositor *compositor, int *otherEnd)
{
    int ends[2];
    if (!compositor || ::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0)
        return nullptr;

    wl_client *client = wl_client_create(compositor->display(), ends[0]);
    if (!client) {
        ::close(ends[0]);
        ::close(ends[1]);
        return nullptr;
    }

    *otherEnd = ends[1];
    return client;
}
