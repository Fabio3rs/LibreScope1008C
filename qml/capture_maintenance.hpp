#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QUrl>

#include "hantek/core/staged_output.hpp"

namespace hantek::qml {

class CaptureMaintenance : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool canSave READ canSave NOTIFY changed)
    Q_PROPERTY(QUrl suggestedFile READ suggestedFile NOTIFY changed)
    Q_PROPERTY(QUrl savedFile READ savedFile NOTIFY changed)

public:
    explicit CaptureMaintenance(QObject* parent = nullptr) : QObject(parent) {
        connect(&process_, &QProcess::errorOccurred, this,
                [this](QProcess::ProcessError error) {
                    if (error == QProcess::FailedToStart) {
                        {
                            finish(
                                tr("Ferramenta de recuperação indisponível."));
                        }
                    }
                });
        connect(&process_, &QProcess::finished, this, &CaptureMaintenance::processFinished);
    }

    bool busy() const { return busy_; }
    QString message() const { return message_; }
    bool canSave() const { return ready_; }
    QUrl suggestedFile() const { return suggested_; }
    QUrl savedFile() const { return saved_; }

    Q_INVOKABLE QUrl folderUrl(const QString& directory) const {
        return directory.isEmpty() ? QUrl() : QUrl::fromLocalFile(directory);
    }
    Q_INVOKABLE QString localFolder(const QUrl& directory) const { return directory.toLocalFile(); }
    Q_INVOKABLE QUrl parentFolder(const QUrl& file) const {
        return file.isLocalFile() ? QUrl::fromLocalFile(QFileInfo(file.toLocalFile()).absolutePath()) : QUrl();
    }
    Q_INVOKABLE void inspect(const QUrl& file) { prepare(file, Operation::Inspect); }
    Q_INVOKABLE void prepareCopy(const QUrl& file) { prepare(file, Operation::CopyPreview); }
    Q_INVOKABLE void prepareSession(const QUrl& file) { prepare(file, Operation::Rebuild); }

    Q_INVOKABLE void cancel() {
        if (!busy_) {
            {
                return;
            }
        }
        cancelled_ = true;
        process_.kill();
    }

    Q_INVOKABLE void save(const QUrl& file) {
        if (busy_ || !ready_ || !file.isLocalFile()) {
            {
                return;
            }
        }
        const auto destination = file.toLocalFile();
        if (operation_ == Operation::CopyPreview) {
            if (!destination.endsWith(".lsrec", Qt::CaseInsensitive)) {
                {
                    return finish(tr("Escolha um nome com a extensão .lsrec."));
                }
            }
            output_ = file;
            launch(Operation::Copy, {source_, destination});
            return;
        }
        if (!destination.endsWith(".json", Qt::CaseInsensitive) ||
            QFileInfo(destination).absolutePath() != QFileInfo(source_).absolutePath()) {
            message_ = tr("Salve o manifesto .json na mesma pasta dos segmentos.");
            emit changed();
            return;
        }

        core::StagedOutput staging;
        const auto native = QFileInfo(destination).filesystemFilePath();
        try {
            if (staging.prepare(native)) {
                QFile staged(QFileInfo(staging.file()).absoluteFilePath());
                if (staged.open(QIODevice::WriteOnly) && staged.write(manifest_) == manifest_.size() &&
                    staged.flush()) {
                    staged.close();
                    if (staged.error() == QFileDevice::NoError && staging.publish(native)) {
                        saved_ = file;
                        ready_ = false;
                        return finish(tr("Manifesto recuperado salvo."));
                    }
                }
            }
        } catch (const std::exception&) {
            // The original files are never opened for writing.
        }
        message_ = tr("Não foi possível salvar. Escolha um nome novo em uma pasta gravável.");
        emit changed();
    }

signals:
    void changed();

private:
    enum class Operation { Inspect, CopyPreview, Rebuild, Copy };

    void prepare(const QUrl& file, Operation operation) {
        if (busy_ || !file.isLocalFile()) {
            {
                return;
            }
        }
        source_ = QFileInfo(file.toLocalFile()).absoluteFilePath();
        saved_ = QUrl();
        suggested_ = QUrl();
        manifest_.clear();
        ready_ = false;
        if (operation == Operation::Rebuild) {
            static const QRegularExpression suffix(
                QStringLiteral(R"((_part[0-9]{4,}(?=\.lsrec$))|(?:\.manifest\.json$))"),
                QRegularExpression::CaseInsensitiveOption);
            source_.remove(suffix);
            if (!source_.endsWith(".lsrec", Qt::CaseInsensitive)) {
                finish(tr("Selecione um segmento .lsrec da sessão ou seu manifesto original."));
                return;
            }
            suggested_ = QUrl::fromLocalFile(source_ + ".recuperado.manifest.json");
            launch(operation, {"--rebuild-manifest", source_, "--skip-damaged"});
        } else {
            if (operation == Operation::CopyPreview) {
                if (!source_.endsWith(".lsrec", Qt::CaseInsensitive)) {
                    finish(tr("Selecione um arquivo .lsrec para recuperar os blocos válidos."));
                    return;
                }
                const QFileInfo info(source_);
                suggested_ = QUrl::fromLocalFile(info.dir().filePath(info.completeBaseName() + ".recuperado.lsrec"));
            }
            launch(operation, {"--inspect", source_});
        }
    }

    void launch(Operation operation, const QStringList& arguments) {
        operation_ = operation;
        cancelled_ = false;
        busy_ = true;
        message_ = tr("Processando captura…");
        const auto directory = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
        const auto executable = QStringLiteral("librescope_recovery.exe");
#else
        const auto executable = QStringLiteral("librescope_recovery");
#endif
        process_.start(QDir(directory).filePath(executable), arguments);
        emit changed();
    }

    void finish(const QString& message) {
        busy_ = false;
        message_ = message;
        emit changed();
    }

    void processFinished(int code, QProcess::ExitStatus status) {
        const auto data = process_.readAllStandardOutput();
        const auto details = QString::fromUtf8(process_.readAllStandardError()).trimmed();
        if (cancelled_) {
            if (operation_ == Operation::Copy) {
                {
                    operation_ = Operation::CopyPreview;
                }
            }
            return finish(tr("Operação cancelada."));
        }
        if (code || status != QProcess::NormalExit) {
            if (operation_ == Operation::Copy) {
                {
                    operation_ = Operation::CopyPreview;
                }
            }
            return finish(details.isEmpty() ? tr("A operação falhou.") : details);
        }
        if (operation_ == Operation::Copy) {
            ready_ = false;
            saved_ = output_;
            return finish(tr("Cópia recuperada salva."));
        }

        const auto report = QJsonDocument::fromJson(data).object();
        if (report.isEmpty()) {
            {
                return finish(tr("Relatório inválido."));
            }
        }
        if (operation_ == Operation::Rebuild) {
            manifest_ = data;
            ready_ = true;
            return finish(tr("%1 blocos encontrados em %2 segmentos. Segmentos omitidos: %3.")
                          .arg(report.value("total_blocks").toString())
                          .arg(report.value("total_segments").toInt())
                          .arg(report.value("omitted_segments").toArray().size()));
        }
        const auto state = report.value("status").toString();
        const auto description = state == "Complete" ? tr("Captura íntegra") :
            state == "RecordedGaps" ? tr("Captura com lacunas registradas") :
            state == "InterruptedRecoverable" ? tr("Captura interrompida") :
            state == "UnsupportedVersion" ? tr("Formato de captura incompatível") :
            tr("Captura corrompida ou incompleta");
        const auto blocks = report.value("blocks").toString();
        ready_ = operation_ == Operation::CopyPreview && blocks.toULongLong() > 0;
        finish(tr("%1. Blocos validados: %2. Lacunas: %3.")
               .arg(description, blocks, report.value("gaps").toString()));
    }

    QProcess process_;
    Operation operation_{Operation::Inspect};
    bool busy_{false};
    bool cancelled_{false};
    bool ready_{false};
    QString source_;
    QString message_;
    QByteArray manifest_;
    QUrl suggested_, saved_, output_;
};

} // namespace hantek::qml
