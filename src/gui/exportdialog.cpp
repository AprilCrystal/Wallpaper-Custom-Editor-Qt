// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "exportdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace wpe::gui {
namespace {
QString suggestedName(const QString &source)
{
    const QFileInfo file(source);
    const auto name = file.fileName().toLower();
    const auto stem = name == "scene.pkg" || name == "project.json"
        ? file.dir().dirName() : file.completeBaseName();
    return stem.isEmpty() ? QString("新项目") : stem + "-导出";
}
} // namespace

std::optional<ProjectExport> showExportDialog(QWidget *parent, const QString &source)
{
    QDialog dialog(parent);
    dialog.setObjectName("exportDialog");
    dialog.setWindowTitle("导出项目");
    auto *form = new QGridLayout(&dialog);
    form->setContentsMargins(18, 18, 18, 14);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(10);
    form->setColumnStretch(1, 1);
    auto field = [&](int row, const QString &text, QWidget *control, int columns = 2) {
        auto *label = new QLabel(text);
        label->setBuddy(control);
        form->addWidget(label, row, 0);
        form->addWidget(control, row, 1, 1, columns);
    };

    auto *format = new QComboBox;
    format->setObjectName("exportFormat");
    format->addItem("打包项目", "packed");
    format->addItem("展开项目", "loose");
    field(0, "格式(&F)", format);
    auto *contents = new QLabel;
    contents->setObjectName("muted");
    contents->setWordWrap(true);
    form->addWidget(contents, 1, 1, 1, 2);
    auto describe = [format, contents] {
        const auto text = format->currentData().toString() == "packed"
            ? QString("包含 project.json 和 scene.pkg。")
            : QString("包含 project.json、scene.json、wpe-package.json 和资源文件。");
        contents->setText(text);
        format->setAccessibleDescription(text);
    };
    QObject::connect(format, &QComboBox::currentIndexChanged, &dialog, describe);
    describe();

    auto *title = new QLineEdit;
    title->setObjectName("exportTitle");
    title->setPlaceholderText("可选，留空使用新目录名");
    field(2, "标题(&T)", title);

    auto *directory = new QLineEdit;
    directory->setObjectName("exportDirectory");
    directory->setPlaceholderText("输入新目录的完整路径");
    field(3, "新目录(&D)", directory, 1);
    auto *browse = new QPushButton("选择上级…");
    browse->setObjectName("exportBrowse");
    browse->setAutoDefault(false);
    browse->setToolTip("选择一个已有文件夹，再修改新目录名");
    form->addWidget(browse, 3, 2);
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        const auto current = QFileInfo(directory->text().trimmed());
        const auto folder = QFileDialog::getExistingDirectory(&dialog, "选择上级目录",
            current.isAbsolute() ? current.absolutePath() : QDir::homePath());
        if (folder.isEmpty()) return;
        auto name = current.fileName();
        if (name.isEmpty() || name == "." || name == "..") name = suggestedName(source);
        const auto path = QDir::toNativeSeparators(QDir(folder).filePath(name));
        directory->setText(path);
        directory->setFocus();
        directory->setSelection(path.size() - name.size(), name.size());
    });

    auto *preview = new QCheckBox("从完整场景生成封面 preview.png");
    preview->setObjectName("exportPreview");
    preview->setChecked(true);
    form->addWidget(preview, 4, 1, 1, 2);
    auto *error = new QLabel;
    error->setObjectName("exportError");
    error->setWordWrap(true);
    error->hide();
    form->addWidget(error, 5, 1, 1, 2);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *submit = buttons->button(QDialogButtonBox::Ok);
    submit->setText("导出");
    submit->setObjectName("exportConfirm");
    submit->setDefault(true);
    submit->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    form->addWidget(buttons, 6, 0, 1, 3);
    QObject::connect(directory, &QLineEdit::textChanged, &dialog, [=](const QString &text) {
        error->hide();
        submit->setEnabled(!text.trimmed().isEmpty());
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    std::optional<ProjectExport> result;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        // The exporter rechecks the destination before publishing the directory.
        const auto path = QDir::fromNativeSeparators(directory->text().trimmed());
        const QFileInfo dest(path);
        if (path.startsWith("//") || !dest.isAbsolute() || dest.fileName().isEmpty())
            error->setText("请输入包含新目录名的本地完整路径。");
        else if (dest.exists() || dest.isSymLink() || dest.isJunction())
            error->setText("该路径已存在。请换一个新目录名。");
        else if (!dest.absoluteDir().exists())
            error->setText("找不到上级目录。请先选择一个已有文件夹。");
        else {
            result = ProjectExport{dest.absoluteFilePath(), format->currentData().toString(),
                                   title->text().trimmed(), preview->isChecked()};
            dialog.accept();
            return;
        }
        error->show();
        directory->setFocus();
        directory->selectAll();
    });
    dialog.resize(560, dialog.sizeHint().height());
    directory->setFocus();
    dialog.exec();
    return result;
}
} // namespace wpe::gui
