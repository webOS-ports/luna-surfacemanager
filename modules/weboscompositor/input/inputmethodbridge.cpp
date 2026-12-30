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

#include "inputmethodbridge.h"
#include "waylandinputmethod.h"
#include "waylandtextmodel.h"
#include "../compositorclient.h"

#include <QCoreApplication>
#include <QDebug>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QTextCharFormat>

#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

namespace
{
// What the compositor would send the client, to the shell's field instead.
class ToField : public WaylandTextModelDelegate
{
public:
    explicit ToField(InputMethodBridge *keyboard) : k(keyboard) {}
    void commitString(wl_resource *, uint32_t, const char *text) override { if (k) k->commit(QString::fromUtf8(text)); }
    void preEditString(wl_resource *, uint32_t, const char *text, const char *) override { if (k) k->preedit(QString::fromUtf8(text)); }
    void preEditStyling(wl_resource *, uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void preEditCursor(wl_resource *, uint32_t, int32_t index) override { if (k) k->setPreeditCursor(index); }
    void deleteSurroundingText(wl_resource *, uint32_t, int32_t index, uint32_t length) override { if (k) k->remove(index, int(length)); }
    void cursorPosition(wl_resource *, uint32_t, int32_t, int32_t) override {}
    void modifiersMap(wl_resource *, struct wl_array *map) override { if (k && map) k->setModifiersMap(QByteArray(static_cast<const char *>(map->data), qsizetype(map->size))); }
    void keySym(wl_resource *, uint32_t, uint32_t, uint32_t sym, uint32_t state, uint32_t modifiers) override { if (k) k->key(sym, state != 0, modifiers); }
    void sendEntered(wl_resource *, wl_resource *) override {}
    void sendLeft(wl_resource *) override { if (k) k->left(); }
    void sendInputPanelState(wl_resource *, uint32_t) override {}
    void sendInputPanelRect(wl_resource *, int32_t, int32_t, uint32_t, uint32_t) override {}

private:
    QPointer<InputMethodBridge> k;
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

InputMethodBridge::~InputMethodBridge()
{
    stop();
    if (m_model)
        wl_client_destroy(wl_resource_get_client(m_model->handle()));
    if (m_otherEnd >= 0)
        ::close(m_otherEnd);
}

void InputMethodBridge::setInputMethod(WaylandInputMethod *method)
{
    if (m_inputMethod == method)
        return;
    const bool wanted = m_wanted;
    setActive(false);
    if (m_inputMethod)
        disconnect(m_inputMethod, &WaylandInputMethod::allowedChanged, this, &InputMethodBridge::retry);
    m_inputMethod = method;
    if (m_inputMethod)
        connect(m_inputMethod, &WaylandInputMethod::allowedChanged, this, &InputMethodBridge::retry);
    emit changed();
    // Still wanted: with the new one, then
    m_wanted = wanted;
    retry();
}

void InputMethodBridge::setField(QQuickItem *field)
{
    if (m_field == field)
        return;
    const bool wanted = m_wanted;
    setActive(false);
    m_field = field;
    emit changed();
    m_wanted = wanted;
    retry();
}

void InputMethodBridge::setActive(bool active)
{
    m_wanted = active;
    if (active == m_active)
        return;
    if (!active)
        stop();
    else if (!start())
        return;
    emit activeChanged();
}

//! What could not be had when it was asked for, now that it may be
void InputMethodBridge::retry()
{
    if (m_wanted && !m_active && m_field && m_inputMethod && m_inputMethod->allowed() && start())
        emit activeChanged();
}

bool InputMethodBridge::start()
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
    // Through the text model, which keeps it: the input method may not be
    // running yet, and is told when it is.
    m_model->describeField(m_contentHint, m_contentPurpose, m_enterKeyType);
    update();
    m_model->requestPanel(true);
    return true;
}

void InputMethodBridge::stop()
{
    if (!m_active)
        return;
    if (!m_preedit.isEmpty())
        commit(QString(m_preedit)); // the word being typed stays, as it is
    m_active = false;
    if (m_model) {
        m_model->requestPanel(false);
        m_model->deactivateWithoutSurface();
    }
}

void InputMethodBridge::left()
{
    if (!m_active)
        return;
    m_active = false;
    // Not to be taken back from the field that has it now
    m_wanted = false;
    emit activeChanged();
    emit lost();
}

void InputMethodBridge::update()
{
    if (!m_active || !m_field || !m_model)
        return;
    const QString text = m_field->inputMethodQuery(Qt::ImSurroundingText).toString();
    const int cursor = m_field->inputMethodQuery(Qt::ImCursorPosition).toInt();
    const int anchor = m_field->inputMethodQuery(Qt::ImAnchorPosition).toInt();
    // In characters: the protocol says bytes, but maliit counts them in the text
    m_model->setSurroundingText(text, uint32_t(cursor), uint32_t(anchor));
}

void InputMethodBridge::commit(const QString &text)
{
    if (!m_active || !m_field)
        return;
    QInputMethodEvent event;
    event.setCommitString(text);
    m_preedit.clear();
    QCoreApplication::sendEvent(m_field, &event);
    update();
}

void InputMethodBridge::preedit(const QString &text)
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

void InputMethodBridge::remove(int start, int length)
{
    if (!m_active || !m_field)
        return;
    QInputMethodEvent event;
    event.setCommitString(QString(), start, length);
    QCoreApplication::sendEvent(m_field, &event);
    update();
}

void InputMethodBridge::setModifiersMap(const QByteArray &names)
{
    m_modifiers.clear();
    for (const QByteArray &name : names.split('\0')) {
        if (name == "Shift")
            m_modifiers.append(Qt::ShiftModifier);
        else if (name == "Control")
            m_modifiers.append(Qt::ControlModifier);
        else if (name == "Mod1")
            m_modifiers.append(Qt::AltModifier);
        else if (name == "Mod4")
            m_modifiers.append(Qt::MetaModifier);
        else
            m_modifiers.append(Qt::NoModifier);
    }
}

Qt::KeyboardModifiers InputMethodBridge::qtModifiers(uint32_t mask) const
{
    Qt::KeyboardModifiers modifiers;
    for (qsizetype bit = 0; bit < m_modifiers.size() && bit < 32; ++bit) {
        if (mask & (1u << bit))
            modifiers |= m_modifiers.at(bit);
    }
    return modifiers;
}

void InputMethodBridge::key(uint32_t sym, bool pressed, uint32_t modifiers)
{
    if (!m_active || !m_field)
        return;
    QString text;
    const int known = qtKey(sym);
    int code = known;
    if (!known) {
        // Any key that types a character, by whichever of its names
        const char32_t c = xkb_keysym_to_utf32(sym);
        if (!c)
            return;
        text = QString::fromUcs4(&c, 1);
        code = text.size() == 1 ? text.at(0).toUpper().unicode() : int(Qt::Key_unknown);
    } else if (known == Qt::Key_Backspace) {
        text = QStringLiteral("\b");
    }
    QKeyEvent event(pressed ? QEvent::KeyPress : QEvent::KeyRelease, code, qtModifiers(modifiers), text);
    QCoreApplication::sendEvent(m_field, &event);
    if (pressed)
        update();
}
