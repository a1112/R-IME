#include "backend.hpp"
#include "client.hpp"
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QtTest>

class SettingsEngineTest : public QObject {
    Q_OBJECT
  private slots:
    void applyBackupAndRestoreUseWorker() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto root = directory.path();
        const auto path = std::filesystem::path(root.toStdString());
        rime_ime::Paths paths{path / "config/r-ime/config.json", path / "data/r-ime",
                              path / "cache/r-ime", path / "runtime/r-ime"};
#ifdef _WIN32
        paths={path/"config/config.json",path/"data",path/"cache",path/"runtime"};
#endif
        std::filesystem::create_directories(path / "runtime");
        auto old_config = rime_ime::default_config();
        old_config["shortcuts"]["toggle_ascii"] = "Alt+Control+J";
        old_config["shortcuts"]["next_page"] = "Control+Alt+j";
        old_config["shortcuts"]["cancel"] = "Control+Shift";
        old_config["custom"] = {{"preserved", true}};
        const auto old_bytes = old_config.dump(4) + "\n\n";
        rime_ime::atomic_write(paths.config, old_bytes);
        auto env = QProcessEnvironment::systemEnvironment();
#ifdef _WIN32
        env.insert("RIME_USER_ROOT",root);
#endif
        env.insert("HOME", root);
        env.insert("XDG_CONFIG_HOME", root + "/config");
        env.insert("XDG_DATA_HOME", root + "/data");
        env.insert("XDG_CACHE_HOME", root + "/cache");
        env.insert("XDG_RUNTIME_DIR", root + "/runtime");
        QProcess engine;
        engine.setProcessEnvironment(env);
        engine.setStandardOutputFile(QProcess::nullDevice());
        engine.setStandardErrorFile(root + "/engine.log");
        auto launch = [&] {
            engine.start(QString::fromUtf8(RIME_SETTINGS_ENGINE_PATH),
                         {"--overlay", QString::fromUtf8(RIME_SETTINGS_OVERLAY_PATH)});
            return engine.waitForStarted();
        };
        QVERIFY(launch());
        struct Guard {
            QProcess &engine;
            ~Guard() {
                engine.terminate();
                if (!engine.waitForFinished(5000)) {
                    engine.kill();
                    engine.waitForFinished();
                }
            }
        } guard{engine};
        auto ready = [&] {
            try {
                rime_ime::Client probe(paths.runtime / "engine.sock");
                auto status = probe.call({{"op", "status"}}, 1000);
                return status.value("ok", false) && !status.value("recovery_required", false);
            } catch (const std::exception &) {
                return false;
            }
        };
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 120000);
        SettingsBackend b(paths, false);
        b.refreshStatus();
        QTRY_VERIFY_WITH_TIMEOUT(!b.busy(), 10000);
        QVERIFY2(b.error().isEmpty(), qPrintable(b.error()));
        QCOMPARE(rime_ime::read_file(paths.config), old_bytes);
        QVERIFY(b.shortcutWarning().contains("toggle_ascii"));
        QVERIFY(b.shortcutWarning().contains("cancel"));
        QVERIFY(b.setValue("shortcuts", "next_page", "F7"));
        QVERIFY(b.setValue("shortcuts", "cancel", "Shift+j"));
        b.apply();
        QTRY_VERIFY_WITH_TIMEOUT(!b.busy(), 10000);
        QVERIFY2(b.error().isEmpty(), qPrintable(b.error()));
        QVERIFY(b.shortcutWarning().isEmpty());
        auto repaired = rime_ime::load_config(paths.config);
        QCOMPARE(repaired["shortcuts"]["next_page"].get<std::string>(), std::string("F7"));
        QVERIFY(repaired["custom"] == old_config["custom"]);
        auto original = paths.config;
        original += ".shortcuts-legacy";
        QCOMPARE(rime_ime::read_file(original), old_bytes);
        rime_ime::Client client(paths.runtime / "engine.sock");
        auto snapshot = client.call({{"op", "configuration"}}, 1000);
        QVERIFY(snapshot.at("config") == repaired);
        QVERIFY(!snapshot.contains("shortcut_warning"));
        SettingsBackend stale(paths, false);
        stale.refreshStatus();
        QTRY_VERIFY_WITH_TIMEOUT(!stale.busy(), 10000);
        QVERIFY2(stale.error().isEmpty(), qPrintable(stale.error()));
        QVERIFY(stale.setValue("appearance", "font_size", 22));
        QVERIFY(b.setValue("appearance", "theme", "dark"));
        const std::string tag = "#项目标签", plain = "普通核查短语";
        const auto phrase_tsv = "auditzz\t" + tag + "\t110\nauditxy\t" + plain + "\t100\n";
        const auto phrase_file = QUrl::fromLocalFile(root + "/import.tsv");
        QVERIFY(b.upsertPhrase(-1, "auditzz", QString::fromStdString(tag), 100));
        QVERIFY(b.upsertPhrase(-1, "auditxy", QString::fromStdString(plain), 100));
        rime_ime::atomic_write(path / "import.tsv",
                               "# no comment\n#auditzx\t人工注释\t100\n" + phrase_tsv);
        QVERIFY(b.importPhrases(phrase_file));
        b.apply();
        QVERIFY(b.busy());
        QTRY_VERIFY_WITH_TIMEOUT(!b.busy(), 180000);
        QVERIFY2(b.error().isEmpty(), qPrintable(b.error()));
        QVERIFY(!b.dirty());
        QCOMPARE(rime_ime::load_config(paths.config)["appearance"]["theme"].get<std::string>(),
                 std::string("dark"));
        stale.apply();
        QTRY_VERIFY_WITH_TIMEOUT(!stale.busy(), 10000);
        QVERIFY(!stale.error().isEmpty());
        QVERIFY(stale.dirty());
        QCOMPARE(stale.value("appearance", "font_size").toInt(), 22);
        QCOMPARE(rime_ime::load_config(paths.config)["appearance"]["font_size"].get<int>(), 16);
        QCOMPARE(rime_ime::read_file(paths.data / "phrases.tsv"), phrase_tsv);
        auto commit = [&](const std::string &code, const std::string &text) {
            const auto session = client.call({{"op", "create"}}, 1000).at("session");
            rime_ime::Json reply;
            for (unsigned char key : code)
                reply = client.call(
                    {{"op", "key"}, {"session", session}, {"keycode", key}, {"modifiers", 0}}, 1000);
            const auto &candidates = reply.at("candidates");
            std::string result;
            for (std::size_t index = 0; index < candidates.size(); ++index) {
                if (candidates[index].at("text") == text) {
                    result = client.call({{"op", "select"}, {"session", session}, {"index", index}},
                                         1000).at("commit").get<std::string>();
                    break;
                }
            }
            client.call({{"op", "destroy"}, {"session", session}}, 1000);
            return result;
        };
        QCOMPARE(commit("auditzz", tag), tag);
        QCOMPARE(commit("auditxy", plain), plain);
        auto file = QUrl::fromLocalFile(root + "/backup.json");
        b.exportBackup(file);
        QTRY_VERIFY_WITH_TIMEOUT(!b.busy(), 180000);
        QVERIFY2(b.error().isEmpty(), qPrintable(b.error()));
        QVERIFY(QFile::exists(file.toLocalFile()));
        QVERIFY(b.setValue("appearance", "theme", "light"));
        b.removePhrase(1);
        b.removePhrase(0);
        b.apply();
        QTRY_VERIFY_WITH_TIMEOUT(!b.busy(), 180000);
        QVERIFY2(b.error().isEmpty(), qPrintable(b.error()));
        QVERIFY(commit("auditzz", tag).empty());
        b.importBackup(file);
        QTRY_VERIFY_WITH_TIMEOUT(!b.busy(), 180000);
        QVERIFY2(b.error().isEmpty(), qPrintable(b.error()));
        QCOMPARE(b.value("appearance", "theme").toString(), QString("dark"));
        QCOMPARE(b.phrases().size(), 2);
        QVERIFY(!b.dirty());
        QCOMPARE(rime_ime::read_file(paths.data / "phrases.tsv"), phrase_tsv);
        QCOMPARE(commit("auditzz", tag), tag);
        QCOMPARE(commit("auditxy", plain), plain);

#ifdef _WIN32
        client.call({{"op", "shutdown"}}, 1000);
#else
        engine.terminate();
#endif
        client.disconnect();
        QVERIFY(engine.state() == QProcess::NotRunning || engine.waitForFinished(10000));
#ifdef _WIN32
        const auto user = paths.data / "rime";
        const auto schema = user / "build" / "rime_ime_pinyin.schema.yaml";
        const auto schema_mtime = std::filesystem::last_write_time(schema);
        rime_ime::atomic_write(user / "rime_ime_phrases.txt",
                               tag + "\tauditzz\t110\n" + plain + "\tauditxy\t100\n");
#endif
        QVERIFY(launch());
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 120000);
#ifdef _WIN32
        QVERIFY(std::filesystem::last_write_time(schema) == schema_mtime);
#endif
        SettingsBackend reopened(paths, false);
        reopened.refreshStatus();
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.busy(), 10000);
        QVERIFY2(reopened.error().isEmpty(), qPrintable(reopened.error()));
        QCOMPARE(reopened.phrases(), b.phrases());
        QCOMPARE(commit("auditzz", tag), tag);
        QCOMPARE(commit("auditxy", plain), plain);
    }
};
QTEST_GUILESS_MAIN(SettingsEngineTest)
#include "settings_engine_test.moc"
