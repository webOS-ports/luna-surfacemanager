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

#ifndef SYSTEMKEYBOARD_H
#define SYSTEMKEYBOARD_H

#include <QPointer>
#include <QQuickItem>

#include <WebOSCoreCompositor/weboscompositorexport.h>

#include "waylandinputmethod.h"

class WaylandTextModel;

/*!
 * The system's keyboard for a text field of the shell's own.
 *
 * The compositor offers the input method to its clients, through a text model
 * for each field. The shell is no client, so its fields had no on-screen
 * keyboard. This is a text model of the compositor's own kind whose other end
 * is an item in this process: what the input method types goes to the item as
 * Qt's input method events, and what the item holds goes back.
 */
class WEBOS_COMPOSITOR_EXPORT SystemKeyboard : public QObject
{
    Q_OBJECT
    //! The compositor's inputMethod
    Q_PROPERTY(WaylandInputMethod *inputMethod READ inputMethod WRITE setInputMethod NOTIFY changed)
    //! The TextInput or TextEdit to type in
    Q_PROPERTY(QQuickItem *field READ field WRITE setField NOTIFY changed)
    //! What the field is for: text_model's content_hint, content_purpose and
    //! enter_key_type. Read when it becomes active.
    Q_PROPERTY(uint contentHint MEMBER m_contentHint NOTIFY changed)
    Q_PROPERTY(uint contentPurpose MEMBER m_contentPurpose NOTIFY changed)
    Q_PROPERTY(uint enterKeyType MEMBER m_enterKeyType NOTIFY changed)
    //! Whether it is being typed in
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)

public:
    explicit SystemKeyboard(QObject *parent = nullptr) : QObject(parent) {}
    ~SystemKeyboard() override;

    WaylandInputMethod *inputMethod() const { return m_inputMethod; }
    void setInputMethod(WaylandInputMethod *method);
    QQuickItem *field() const { return m_field; }
    void setField(QQuickItem *field);

    bool active() const { return m_active; }
    void setActive(bool active);

    // From the input method
    void commit(const QString &text);
    void preedit(const QString &text);
    void setPreeditCursor(int bytes) { m_preeditCursor = bytes; }
    void remove(int start, int length);
    void key(uint32_t sym, bool pressed);
    void left();

    //! Tells the input method what is in the field and where the cursor is
    Q_INVOKABLE void update();

signals:
    void changed();
    void activeChanged();
    //! The input method went to another field, or away
    void lost();

private:
    bool start();
    void stop();

    QPointer<WaylandInputMethod> m_inputMethod;
    QPointer<QQuickItem> m_field;
    // The compositor's, tied to a client that is only there because a Wayland
    // resource has to have one, and goes with it.
    QPointer<WaylandTextModel> m_model;
    int m_otherEnd = -1;
    uint m_contentHint = 0;
    uint m_contentPurpose = 0;
    uint m_enterKeyType = 0;
    int m_preeditCursor = 0;
    QString m_preedit;
    bool m_active = false;
};

#endif // SYSTEMKEYBOARD_H
