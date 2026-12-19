// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "pythondialog.h"
#include "application.h"
#include "mime.h"
#include "pythoninterpreter.h"
#include "qtutils.h"
#include "session.h"
#include "ui.h"
#include <QAction>
#include <QApplication>
#include <QDrag>
#include <QDropEvent>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QShortcut>
#include <QStyle>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>

// generated files
#include "ui_pythondialog.h"

namespace stageviz {

class PythonDialogPrivate : public QObject {
public:
    void init();
    bool eventFilter(QObject* object, QEvent* event) override;
    void executeCode(const QString& code);
    void startScriptDrag(QPlainTextEdit* edit);
    void updateClearButton();
    bool isPointInSelection(QPlainTextEdit* edit, const QPoint& pos) const;
    void showEditorContextMenu(const QPoint& pos);
    bool findText(const QString& text, QTextDocument::FindFlags flags = {});
    void findNext();
    void findPrevious();
    void focusFind();
    QString searchText() const;
    void resetSearchStart(QTextDocument::FindFlags flags);

public Q_SLOTS:
    void run();
    void clear();
    void stageChanged(UsdStageRefPtr stage, Session::LoadPolicy policy, Session::StageStatus status);
    void showLogContextMenu(const QPoint& pos);

public:
    struct Data {
        QPoint dragStartPos;
        bool dragCandidate = false;
        QPointer<QPlainTextEdit> dragSourceEdit;
        QString lastSearch;
        QScopedPointer<Ui_PythonDialog> ui;
        QPointer<PythonDialog> dialog;
    };
    Data d;
};

void
PythonDialogPrivate::init()
{
    d.ui.reset(new Ui_PythonDialog());
    d.ui->setupUi(d.dialog.data());
    d.ui->run->setIcon(ui()->icon(UI::IconRole::Run));
    d.ui->clear->setIcon(ui()->icon(UI::IconRole::Clear));
    d.ui->next->setIcon(ui()->icon(UI::IconRole::Right));
    d.ui->previous->setIcon(ui()->icon(UI::IconRole::Left));
    d.ui->log->setReadOnly(true);
    d.ui->log->setContextMenuPolicy(Qt::CustomContextMenu);
    d.ui->log->setAcceptDrops(false);
    d.ui->log->installEventFilter(this);
    d.ui->editor->setAcceptDrops(true);
    d.ui->editor->setContextMenuPolicy(Qt::CustomContextMenu);
    d.ui->editor->viewport()->installEventFilter(this);
    d.ui->find->installEventFilter(this);

    // connect
    QObject::connect(d.ui->run, &QToolButton::clicked, this, &PythonDialogPrivate::run);
    QObject::connect(d.ui->clear, &QToolButton::clicked, this, &PythonDialogPrivate::clear);
    QObject::connect(d.ui->next, &QToolButton::clicked, this, &PythonDialogPrivate::findNext);
    QObject::connect(d.ui->previous, &QToolButton::clicked, this, &PythonDialogPrivate::findPrevious);
    QObject::connect(d.ui->editor->document(), &QTextDocument::contentsChanged, this,
                     &PythonDialogPrivate::updateClearButton);

    QObject::connect(d.ui->log, &QWidget::customContextMenuRequested, this, &PythonDialogPrivate::showLogContextMenu);
    QObject::connect(d.ui->editor, &QWidget::customContextMenuRequested, this,
                     &PythonDialogPrivate::showEditorContextMenu);

    QObject::connect(d.ui->find, &QLineEdit::textChanged, this, [this](const QString&) { d.lastSearch.clear(); });

    QObject::connect(d.ui->find, &QLineEdit::returnPressed, this, [this]() {
        if (QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier))
            findPrevious();
        else
            findNext();
    });

    QObject::connect(session(), &Session::stageChanged, this, &PythonDialogPrivate::stageChanged);

    auto* find = new QShortcut(QKeySequence::Find, d.dialog.data());
    find->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(find, &QShortcut::activated, this, [this]() { focusFind(); });
    auto* run = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), d.dialog.data());
    run->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(run, &QShortcut::activated, d.ui->run, &QAbstractButton::click);

    updateClearButton();
}

bool
PythonDialogPrivate::eventFilter(QObject* object, QEvent* event)
{
    if (object == d.ui->log) {
        if (event->type() == QEvent::ShortcutOverride) {
            auto* keyEvent = static_cast<QKeyEvent*>(event);

            if (keyEvent->matches(QKeySequence::SelectAll) || keyEvent->matches(QKeySequence::Copy)) {
                event->accept();
                return true;
            }
        }

        if (event->type() == QEvent::KeyPress) {
            auto* keyEvent = static_cast<QKeyEvent*>(event);

            if (keyEvent->matches(QKeySequence::SelectAll)) {
                d.ui->log->selectAll();
                return true;
            }

            if (keyEvent->matches(QKeySequence::Copy)) {
                d.ui->log->copy();
                return true;
            }
        }
    }

    if (object == d.ui->find && event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            d.ui->find->clearFocus();
            d.ui->editor->setFocus();
            return true;
        }
    }

    if (object == d.ui->editor->viewport()) {
        QPlainTextEdit* edit = d.ui->editor;
        if (!edit)
            return QObject::eventFilter(object, event);

        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            if (mouseEvent->button() == Qt::LeftButton) {
                d.dragStartPos = mouseEvent->pos();
                d.dragCandidate = false;
                d.dragSourceEdit = nullptr;

                if (isPointInSelection(edit, mouseEvent->pos())) {
                    d.dragCandidate = true;
                    d.dragSourceEdit = edit;
                }
            }
            break;
        }

        case QEvent::MouseMove: {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            if (!(mouseEvent->buttons() & Qt::LeftButton))
                break;
            if (!d.dragCandidate || d.dragSourceEdit != edit)
                break;
            if ((mouseEvent->pos() - d.dragStartPos).manhattanLength() < QApplication::startDragDistance())
                break;
            if (!edit->textCursor().hasSelection())
                break;

            startScriptDrag(edit);
            d.dragCandidate = false;
            d.dragSourceEdit = nullptr;
            return true;
        }

        case QEvent::MouseButtonRelease:
            d.dragCandidate = false;
            d.dragSourceEdit = nullptr;
            break;

        case QEvent::DragEnter: {
            auto* dragEvent = static_cast<QDragEnterEvent*>(event);
            const QMimeData* mimeData = dragEvent->mimeData();

            if (mimeData->hasFormat(mime::script) || mimeData->hasUrls() || mimeData->hasText()) {
                dragEvent->acceptProposedAction();
                return true;
            }
            break;
        }

        case QEvent::DragMove: {
            auto* dragEvent = static_cast<QDragMoveEvent*>(event);
            const QMimeData* mimeData = dragEvent->mimeData();

            if (mimeData->hasFormat(mime::script) || mimeData->hasUrls() || mimeData->hasText()) {
                dragEvent->acceptProposedAction();
                return true;
            }
            break;
        }

        case QEvent::Drop: {
            auto* dropEvent = static_cast<QDropEvent*>(event);
            const QMimeData* mimeData = dropEvent->mimeData();

            QString code;

            if (mimeData->hasFormat(mime::script)) {
                code = QString::fromUtf8(mimeData->data(mime::script));
            }
            else if (mimeData->hasUrls()) {
                for (const QUrl& url : mimeData->urls()) {
                    if (!url.isLocalFile())
                        continue;

                    QFile file(url.toLocalFile());
                    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                        continue;

                    const QString contents = QString::fromUtf8(file.readAll());
                    if (contents.isEmpty())
                        continue;

                    if (!code.isEmpty())
                        code += QLatin1Char('\n');

                    code += contents;
                }
            }
            else if (mimeData->hasText()) {
                code = mimeData->text();
            }

            code = qt::normalizeNewlines(code).trimmed();
            if (!code.isEmpty()) {
                QTextCursor cursor = d.ui->editor->cursorForPosition(dropEvent->position().toPoint());
                d.ui->editor->setTextCursor(cursor);
                d.ui->editor->insertPlainText(code);
                dropEvent->acceptProposedAction();
                updateClearButton();
                return true;
            }

            break;
        }

        default: break;
        }
    }

    return QObject::eventFilter(object, event);
}

void
PythonDialogPrivate::startScriptDrag(QPlainTextEdit* edit)
{
    if (!edit)
        return;

    QString code = qt::normalizeNewlines(edit->textCursor().selectedText()).trimmed();
    if (code.isEmpty())
        return;

    auto* mimeData = new QMimeData();
    mimeData->setData(mime::script, code.toUtf8());
    mimeData->setText(code);

    auto* drag = new QDrag(edit);
    drag->setMimeData(mimeData);
    drag->setPixmap(ui()->icon(UI::IconRole::Code));
    drag->exec(Qt::CopyAction);
}

void
PythonDialogPrivate::updateClearButton()
{
    const bool enabled = d.ui->editor->isEnabled() && !d.ui->editor->document()->isEmpty();
    d.ui->clear->setEnabled(enabled);
}

bool
PythonDialogPrivate::isPointInSelection(QPlainTextEdit* edit, const QPoint& pos) const
{
    if (!edit)
        return false;

    QTextCursor selection = edit->textCursor();
    if (!selection.hasSelection())
        return false;

    const int selStart = selection.selectionStart();
    const int selEnd = selection.selectionEnd();

    QTextCursor hit = edit->cursorForPosition(pos);
    const int hitPos = hit.position();

    return hitPos >= selStart && hitPos < selEnd;
}

void
PythonDialogPrivate::executeCode(const QString& code)
{
    auto* interpreter = pythonInterpreter();
    const QString trimmed = code.trimmed();
    if (trimmed.isEmpty())
        return;

    d.ui->log->appendPlainText(">>> " + trimmed);

    const QString result = interpreter->executeScript(trimmed);
    if (!result.isEmpty())
        d.ui->log->appendPlainText(result);

    d.ui->log->appendPlainText("");
}

QString
PythonDialogPrivate::searchText() const
{
    return d.ui->find->text().trimmed();
}

void
PythonDialogPrivate::resetSearchStart(QTextDocument::FindFlags flags)
{
    if (!d.ui || !d.ui->editor)
        return;

    QTextCursor cursor = d.ui->editor->textCursor();
    cursor.movePosition(flags.testFlag(QTextDocument::FindBackward) ? QTextCursor::End : QTextCursor::Start);
    d.ui->editor->setTextCursor(cursor);
}

void
PythonDialogPrivate::focusFind()
{
    d.ui->find->setFocus();
    d.ui->find->selectAll();
}

bool
PythonDialogPrivate::findText(const QString& text, QTextDocument::FindFlags flags)
{
    if (text.isEmpty())
        return false;

    if (d.lastSearch != text) {
        d.lastSearch = text;
        resetSearchStart(flags);
    }

    if (d.ui->editor->find(text, flags))
        return true;

    resetSearchStart(flags);
    return d.ui->editor->find(text, flags);
}

void
PythonDialogPrivate::findNext()
{
    const QString text = searchText();
    if (text.isEmpty())
        return;

    findText(text);
}

void
PythonDialogPrivate::findPrevious()
{
    const QString text = searchText();
    if (text.isEmpty())
        return;

    findText(text, QTextDocument::FindBackward);
}

void
PythonDialogPrivate::stageChanged(UsdStageRefPtr stage, Session::LoadPolicy policy, Session::StageStatus status)
{
    Q_UNUSED(stage);
    Q_UNUSED(policy);

    const bool enabled = (status == Session::StageStatus::Loaded);
    d.ui->run->setEnabled(enabled);
    d.ui->editor->setEnabled(enabled);
    d.ui->log->setEnabled(enabled);
    d.ui->find->setEnabled(enabled);
    d.ui->next->setEnabled(enabled);
    d.ui->previous->setEnabled(enabled);
    updateClearButton();
}

void
PythonDialogPrivate::showLogContextMenu(const QPoint& pos)
{
    QMenu* menu = d.ui->log->createStandardContextMenu();
    menu->addSeparator();

    QAction* clearAction = menu->addAction(ui()->icon(UI::IconRole::Clear), tr("Clear"));
    clearAction->setEnabled(!d.ui->log->toPlainText().isEmpty());

    QObject::connect(clearAction, &QAction::triggered, this, [this]() { d.ui->log->clear(); });

    menu->exec(d.ui->log->viewport()->mapToGlobal(pos));
    delete menu;
}

void
PythonDialogPrivate::showEditorContextMenu(const QPoint& pos)
{
    QMenu* menu = d.ui->editor->createStandardContextMenu();
    menu->addSeparator();

    QAction* findAction = menu->addAction(tr("Find"));
    QObject::connect(findAction, &QAction::triggered, this, [this]() { focusFind(); });

    QAction* findNextAction = menu->addAction(tr("Find next"));
    QObject::connect(findNextAction, &QAction::triggered, this, [this]() { findNext(); });

    QAction* findPreviousAction = menu->addAction(tr("Find previous"));
    QObject::connect(findPreviousAction, &QAction::triggered, this, [this]() { findPrevious(); });

    menu->exec(d.ui->editor->viewport()->mapToGlobal(pos));
    delete menu;
}

void
PythonDialogPrivate::run()
{
    executeCode(d.ui->editor->toPlainText());
}

void
PythonDialogPrivate::clear()
{
    d.ui->editor->clear();
    updateClearButton();
}

PythonDialog::PythonDialog(QWidget* parent)
    : QWidget(parent)
    , p(new PythonDialogPrivate())
{
    p->d.dialog = this;
    p->init();
}

PythonDialog::~PythonDialog() = default;

}  // namespace stageviz
