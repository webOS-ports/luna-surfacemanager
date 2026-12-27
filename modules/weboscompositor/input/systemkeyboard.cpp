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

#include "systemkeyboard.h"
#include "waylandinputmethod.h"
#include "waylandtextmodel.h"
#include "../compositorclient.h"

#include <QCoreApplication>
#include <QDebug>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QTextCharFormat>

#include <unistd.h>

namespace
{
// What the compositor would send the client, to the shell's field instead.
class ToField : public WaylandTextModelDelegate
{
public:
    explicit ToField(SystemKeyboard *keyboard) : k(keyboard) {}
    void commitString(wl_resource *, uint32_t, const char *text) override { if (k) k->commit(QString::fromUtf8(text)); }
    void preEditString(wl_resource *, uint32_t, const char *text, const char *) override { if (k) k->preedit(QString::fromUtf8(text)); }
    void preEditStyling(wl_resource *, uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void preEditCursor(wl_resource *, uint32_t, int32_t index) override { if (k) k->setPreeditCursor(index); }
    void deleteSurroundingText(wl_resource *, uint32_t, int32_t index, uint32_t length) override { if (k) k->remove(index, int(length)); }
    void cursorPosition(wl_resource *, uint32_t, int32_t, int32_t) override {}
    void modifiersMap(wl_resource *, struct wl_array *) override {}
    void keySym(wl_resource *, uint32_t, uint32_t, uint32_t sym, uint32_t state, uint32_t) override { if (k) k->key(sym, state != 0); }
    void sendEntered(wl_resource *, wl_resource *) override {}
    void sendLeft(wl_resource *) override { if (k) k->left(); }
    void sendInputPanelState(wl_resource *, uint32_t) override {}
    void sendInputPanelRect(wl_resource *, int32_t, int32_t, uint32_t, uint32_t) override {}

private:
    QPointer<SystemKeyboard> k;
};

int qtKey(uint32_t sym)
{
    switch (sym) {
    case 0xff08: return Qt::Key_Backspace;
    case 0xff09: return Qt::Key_Tab;
    case 0xff0d: return Qt::Key_Return;
    case 0xff8d: return Qt::Key_Enter;
    case 0xff1b: return Qt::Key_Escape;
    case 0xff50: return Qt::Key_Home;
    case 0xff51: return Qt::Key_Left;
    case 0xff52: return Qt::Key_Up;
    case 0xff53: return Qt::Key_Right;
    case 0xff54: return Qt::Key_Down;
    case 0xff57: return Qt::Key_End;
    case 0xffff: return Qt::Key_Delete;
    default: return 0;
    }
}
} // namespace

SystemKeyboard::~SystemKeyboard()
{
    stop();
    if (m_model)
        wl_client_destroy(wl_resource_get_client(m_model->handle()));
    if (m_otherEnd >= 0)
        ::close(m_otherEnd);
}

void SystemKeyboard::setInputMethod(WaylandInputMethod *method)
{
    if (m_inputMethod == method)
        return;
    setActive(false);
    m_inputMethod = method;
    emit changed();
}

void SystemKeyboard::setField(QQuickItem *field)
{
    if (m_field == field)
        return;
    setActive(false);
    m_field = field;
    emit changed();
}

void SystemKeyboard::setActive(bool active)
{
    if (active == m_active)
        return;
    if (!active)
        stop();
    else if (!start())
        return;
    emit activeChanged();
}

bool SystemKeyboard::start()
{
    if (!m_field || !m_inputMethod) {
        qWarning() << "No field, or no input method to type in it with";
        return false;
    }
    if (!m_model) {
        if (m_otherEnd >= 0)
            ::close(m_otherEnd);
        m_otherEnd = -1;
        wl_client *client = createInProcessClient(m_inputMethod->compositor(), &m_otherEnd);
        if (!client)
            return false;
        // The first id after the wl_display's
        m_model = new WaylandTextModel(nullptr, client, nullptr, 2);
        m_model->setDelegate(new ToField(this));
    }
    m_preedit.clear();
    if (!m_model->activateWithoutSurface(m_inputMethod))
        return false;
    m_active = true;
    emit m_model->contentTypeChanged(m_contentHint, m_contentPurpose);
    emit m_model->enterKeyTypeChanged(m_enterKeyType);
    update();
    emit m_model->showInputPanel();
    return true;
}

void SystemKeyboard::stop()
{
    if (!m_active)
        return;
    if (!m_preedit.isEmpty())
        commit(QString(m_preedit)); // the word being typed stays, as it is
    m_active = false;
    if (m_model) {
        emit m_model->hideInputPanel();
        m_model->deactivateWithoutSurface();
    }
}

void SystemKeyboard::left()
{
    if (!m_active)
        return;
    m_active = false;
    emit activeChanged();
    emit lost();
}

void SystemKeyboard::update()
{
    if (!m_active || !m_field || !m_model)
        return;
    const QString text = m_field->inputMethodQuery(Qt::ImSurroundingText).toString();
    const int cursor = m_field->inputMethodQuery(Qt::ImCursorPosition).toInt();
    const int anchor = m_field->inputMethodQuery(Qt::ImAnchorPosition).toInt();
    // In characters: the protocol says bytes, but maliit counts them in the text
    emit m_model->surroundingTextChanged(text, uint32_t(cursor), uint32_t(anchor));
}

void SystemKeyboard::commit(const QString &text)
{
    if (!m_active || !m_field)
        return;
    QInputMethodEvent event;
    event.setCommitString(text);
    m_preedit.clear();
    QCoreApplication::sendEvent(m_field, &event);
    update();
}

void SystemKeyboard::preedit(const QString &text)
{
    if (!m_active || !m_field || (text.isEmpty() && m_preedit.isEmpty()))
        return;
    m_preedit = text;
    const int cursor = QString::fromUtf8(text.toUtf8().left(qMax(0, m_preeditCursor))).size();
    QTextCharFormat underlined;
    underlined.setFontUnderline(true);
    QInputMethodEvent event(text, { { QInputMethodEvent::Cursor, cursor, 1, QVariant() },
                                    { QInputMethodEvent::TextFormat, 0, int(text.size()), underlined } });
    QCoreApplication::sendEvent(m_field, &event);
}

void SystemKeyboard::remove(int start, int length)
{
    if (!m_active || !m_field)
        return;
    QInputMethodEvent event;
    event.setCommitString(QString(), start, length);
    QCoreApplication::sendEvent(m_field, &event);
}

void SystemKeyboard::key(uint32_t sym, bool pressed)
{
    if (!m_active || !m_field)
        return;
    QString text;
    const int known = qtKey(sym);
    int code = known;
    if (!known) {
        // Latin-1 as it is, and the rest of Unicode above a million
        const char32_t c = sym >= 0x01000000 ? sym - 0x01000000 : sym < 0x100 ? sym : 0;
        if (!c)
            return;
        text = QString::fromUcs4(&c, 1);
        code = text.at(0).toUpper().unicode();
    } else if (known == Qt::Key_Backspace) {
        text = QStringLiteral("\b");
    }
    QKeyEvent event(pressed ? QEvent::KeyPress : QEvent::KeyRelease, code, Qt::NoModifier, text);
    QCoreApplication::sendEvent(m_field, &event);
    if (pressed)
        update();
}
