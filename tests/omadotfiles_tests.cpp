#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class FakeFilePicker : public FilePicker {
public:
    QString pickedPath;
    void openFolder(const QString &, const QString &) override {
        if (!pickedPath.isEmpty())
            emit folderPicked(pickedPath);
    }
};

class OmaDotfilesTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void trackModifyAndUntrackDotfile() {
        QTemporaryDir homeDir, cfgDir;
        QVERIFY(write(homeDir.filePath(".bashrc"), "export EDITOR=nvim\n"));

        Backend backend(homeDir.path(), cfgDir.path());
        backend.trackItem(".bashrc");

        QFileInfo linkInfo(homeDir.filePath(".bashrc"));
        QVERIFY(linkInfo.isSymLink());
        QVERIFY(QFileInfo::exists(homeDir.filePath("dotfiles/.bashrc")));
        QVERIFY(backend.repoInitialized());
        QCOMPARE(backend.trackedCount(), 1);

        // Select .bashrc and confirm diff updates when modified.
        int bashIdx = -1;
        for (int i = 0; i < backend.items().size(); ++i) {
            if (backend.items()[i].toMap().value("relPath").toString() == ".bashrc")
                bashIdx = i;
        }
        QVERIFY(bashIdx >= 0);
        backend.setSelectedIndex(bashIdx);
        QCOMPARE(backend.selectedItem().value("status").toString(), QString("modified"));
        QVERIFY(backend.diffText().contains(".bashrc"));

        // Untrack restores a real file and removes the repository copy.
        backend.untrackItem(".bashrc");
        QFileInfo restored(homeDir.filePath(".bashrc"));
        QVERIFY(restored.exists());
        QVERIFY(!restored.isSymLink());
        QVERIFY(!QFileInfo::exists(homeDir.filePath("dotfiles/.bashrc")));
    }

    void deployConflictCreatesBackup() {
        QTemporaryDir homeDir, cfgDir;
        QVERIFY(QDir(homeDir.path()).mkpath("dotfiles"));
        QVERIFY(write(homeDir.filePath(".bashrc"), "local version\n"));
        QVERIFY(write(homeDir.filePath("dotfiles/.bashrc"), "repo version\n"));

        Backend backend(homeDir.path(), cfgDir.path());
        backend.deployItem(".bashrc");

        QFileInfo linkInfo(homeDir.filePath(".bashrc"));
        QVERIFY(linkInfo.isSymLink());
        QFile linked(homeDir.filePath(".bashrc"));
        QVERIFY(linked.open(QIODevice::ReadOnly));
        QCOMPARE(linked.readAll(), QByteArray("repo version\n"));

        const QStringList backups = QDir(homeDir.path()).entryList({".bashrc.bak.*"}, QDir::Files | QDir::Hidden);
        QCOMPARE(backups.size(), 1);
        QFile backup(homeDir.filePath(backups.first()));
        QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), QByteArray("local version\n"));
    }

    void conflictShowsDiffAndSupportsKeepLocalAndReplaceLocal() {
        QTemporaryDir homeDir, cfgDir;
        QVERIFY(QDir(homeDir.path()).mkpath("dotfiles/.config/foot"));
        QVERIFY(QDir(homeDir.path()).mkpath(".config/foot"));
        QVERIFY(write(homeDir.filePath(".config/foot/foot.ini"), "font=local\n"));
        QVERIFY(write(homeDir.filePath("dotfiles/.config/foot/foot.ini"), "font=repo\n"));

        QVERIFY(write(homeDir.filePath(".bashrc"), "local bashrc\n"));
        QVERIFY(write(homeDir.filePath("dotfiles/.bashrc"), "repo bashrc\n"));

        Backend backend(homeDir.path(), cfgDir.path());

        // Find .bashrc and verify conflict diff shows both versions.
        int bashIdx = -1;
        for (int i = 0; i < backend.items().size(); ++i) {
            if (backend.items()[i].toMap().value("relPath").toString() == ".bashrc")
                bashIdx = i;
        }
        QVERIFY(bashIdx >= 0);
        backend.setSelectedIndex(bashIdx);
        QCOMPARE(backend.selectedItem().value("status").toString(), QString("conflict"));
        QVERIFY(backend.diffText().contains("-repo bashrc"));
        QVERIFY(backend.diffText().contains("+local bashrc"));

        // Keep local: copies local into repo and symlinks.
        backend.keepLocalItem(".bashrc");
        QVERIFY(QFileInfo(homeDir.filePath(".bashrc")).isSymLink());
        QFile repoBash(homeDir.filePath("dotfiles/.bashrc"));
        QVERIFY(repoBash.open(QIODevice::ReadOnly));
        QCOMPARE(repoBash.readAll(), QByteArray("local bashrc\n"));

        // Replace local: discards local copy without creating a .bak backup and symlinks repo.
        backend.replaceLocalWithRepo(".config/foot");
        QVERIFY(QFileInfo(homeDir.filePath(".config/foot")).isSymLink());
        QFile footCfg(homeDir.filePath(".config/foot/foot.ini"));
        QVERIFY(footCfg.open(QIODevice::ReadOnly));
        QCOMPARE(footCfg.readAll(), QByteArray("font=repo\n"));
        const QStringList backups = QDir(homeDir.filePath(".config")).entryList({"foot.bak.*"}, QDir::AllEntries | QDir::Hidden);
        QVERIFY(backups.isEmpty());
    }

    void customPathValidation() {
        QTemporaryDir homeDir, cfgDir;
        Backend backend(homeDir.path(), cfgDir.path());

        QVERIFY(!backend.addCustomItem("../etc/passwd"));
        QVERIFY(!backend.addCustomItem("/etc/hosts"));
        QVERIFY(backend.addCustomItem("~/.config/nvim"));
        QCOMPARE(backend.selectedItem().value("relPath").toString(), QString(".config/nvim"));
        backend.removeCustomItem(".config/nvim");
    }

    void switchToExistingClonedRepoPreservesOriginAndDiscoversFiles() {
        QTemporaryDir homeDir, cfgDir, clonedRepo;
        QVERIFY(QDir(clonedRepo.path()).mkpath(".config/nvim"));
        QVERIFY(write(clonedRepo.filePath(".config/nvim/init.lua"), "-- nvim\n"));
        QVERIFY(write(clonedRepo.filePath(".zshrc"), "# zsh\n"));

        QProcess git;
        git.setWorkingDirectory(clonedRepo.path());
        git.start("git", {"init"});
        QVERIFY(git.waitForFinished(5000));
        git.start("git", {"remote", "add", "origin", "git@github.com:example/dotfiles.git"});
        QVERIFY(git.waitForFinished(5000));

        Backend backend(homeDir.path(), cfgDir.path());
        backend.setRepoSettings(clonedRepo.path(), "");

        QCOMPARE(backend.repoPath(), QDir(clonedRepo.path()).absolutePath());
        QCOMPARE(backend.remoteUrl(), QString("git@github.com:example/dotfiles.git"));

        bool foundNvim = false;
        bool foundZsh = false;
        for (const QVariant &v : backend.items()) {
            const QString rel = v.toMap().value("relPath").toString();
            if (rel == ".config/nvim")
                foundNvim = true;
            if (rel == ".zshrc")
                foundZsh = true;
        }
        QVERIFY(foundNvim);
        QVERIFY(foundZsh);
    }

    void folderPickerEmitsSelectedRepoPath() {
        QTemporaryDir homeDir, cfgDir, chosenDir;
        FakeFilePicker picker;
        picker.pickedPath = chosenDir.path();
        Backend backend(homeDir.path(), cfgDir.path(), &picker);

        QSignalSpy spy(&backend, &Backend::repoFolderPicked);
        backend.pickRepoFolder();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.takeFirst().at(0).toString(), chosenDir.path());
    }

    void stowRepoDiscoveryAndSelectiveDeploy() {
        QTemporaryDir homeDir, cfgDir, stowRepo;
        QVERIFY(QDir(stowRepo.path()).mkpath("ghostty/.config/ghostty"));
        QVERIFY(write(stowRepo.filePath("ghostty/.config/ghostty/config"), "font-size = 12\n"));
        QVERIFY(QDir(stowRepo.path()).mkpath("zed/.config/zed"));
        QVERIFY(write(stowRepo.filePath("zed/.config/zed/settings.json"), "{}\n"));
        QVERIFY(QDir(stowRepo.path()).mkpath("zsh"));
        QVERIFY(write(stowRepo.filePath("zsh/.zshrc"), "# zsh\n"));

        Backend backend(homeDir.path(), cfgDir.path());
        backend.setRepoSettings(stowRepo.path(), "");

        QCOMPARE(backend.trackedCount(), 3);
        QCOMPARE(backend.selectedCount(), 0);

        int ghosttyMatches = 0;
        QString ghosttyRepoRel;
        bool foundZed = false;
        bool foundZsh = false;
        for (const QVariant &v : backend.items()) {
            const QVariantMap map = v.toMap();
            const QString rel = map.value("relPath").toString();
            if (rel == ".config/ghostty") {
                ++ghosttyMatches;
                ghosttyRepoRel = map.value("repoRelPath").toString();
            } else if (rel == ".config/zed") {
                foundZed = true;
            } else if (rel == ".zshrc") {
                foundZsh = true;
            }
        }
        QCOMPARE(ghosttyMatches, 1);
        QCOMPARE(ghosttyRepoRel, QString("ghostty/.config/ghostty"));
        QVERIFY(foundZed);
        QVERIFY(foundZsh);

        // Select only ghostty and zed, leaving .zshrc unchecked.
        backend.setItemSelected(".config/ghostty", true);
        backend.setItemSelected(".config/zed", true);
        QCOMPARE(backend.selectedCount(), 2);
        QCOMPARE(backend.selectedDeployableCount(), 2);

        backend.deploySelected();

        QFileInfo ghosttyLink(homeDir.filePath(".config/ghostty"));
        QVERIFY(ghosttyLink.isSymLink());
        QCOMPARE(QFileInfo(ghosttyLink.symLinkTarget()).canonicalFilePath(),
                 QFileInfo(stowRepo.filePath("ghostty/.config/ghostty")).canonicalFilePath());

        QFileInfo zedLink(homeDir.filePath(".config/zed"));
        QVERIFY(zedLink.isSymLink());
        QCOMPARE(QFileInfo(zedLink.symLinkTarget()).canonicalFilePath(),
                 QFileInfo(stowRepo.filePath("zed/.config/zed")).canonicalFilePath());

        QVERIFY(!QFileInfo(homeDir.filePath(".zshrc")).exists());
        QVERIFY(!QFileInfo(homeDir.filePath(".zshrc")).isSymLink());
        QCOMPARE(backend.selectedDeployableCount(), 0);

        // Selection persists across restarts.
        Backend reloaded(homeDir.path(), cfgDir.path());
        QCOMPARE(reloaded.selectedCount(), 2);
        reloaded.selectAllItems();
        QCOMPARE(reloaded.selectedCount(), 3);
        reloaded.deselectAllItems();
        QCOMPARE(reloaded.selectedCount(), 0);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme, and home, so the test never touches the user's files.
        QTemporaryDir dir, homeDir, cfgDir;
        QVERIFY(write(homeDir.filePath(".bashrc"), "export PATH=$HOME/.local/bin:$PATH\n"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(homeDir.path(), cfgDir.path());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // The first item is .bashrc (untracked); Space tracks and symlinks it.
        QCOMPARE(backend.selectedItem().value("relPath").toString(), QString(".bashrc"));
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(backend.trackedCount(), 1);
        QVERIFY(QFileInfo(homeDir.filePath(".bashrc")).isSymLink());

        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        auto *addDialog = window->findChild<QObject *>("addDialog");
        QVERIFY(addDialog);
        QTest::keyClick(window, 'n');
        QTRY_VERIFY(addDialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!addDialog->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmaDotfilesTests)
#include "omadotfiles_tests.moc"
