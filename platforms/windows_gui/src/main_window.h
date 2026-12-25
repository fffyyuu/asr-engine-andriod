#pragma once

#include <QMainWindow>
#include <QThread>
#include <memory>

QT_BEGIN_NAMESPACE
class QTextEdit;
class QPushButton;
class QProgressBar;
class QLabel;
class QLineEdit;
QT_END_NAMESPACE

namespace asr {
class Engine;
}

// 后台识别线程
class RecognizeWorker : public QThread {
    Q_OBJECT
public:
    explicit RecognizeWorker(const QString& wavPath, const QString& modelDir, QObject* parent = nullptr);
    ~RecognizeWorker();

    void stop();

signals:
    void progressUpdated(int percent, const QString& status);
    void partialResult(const QString& text);
    void sentenceResult(const QString& text, int sentenceIndex);
    void finished(bool success, const QString& message);

protected:
    void run() override;

private:
    QString wavPath_;
    QString modelDir_;
    std::atomic<bool> shouldStop_{false};
};

// 主窗口
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow();

private slots:
    void onSelectFile();
    void onStartRecognize();
    void onSaveResult();
    void onClearResult();
    void onProgressUpdated(int percent, const QString& status);
    void onPartialResult(const QString& text);
    void onSentenceResult(const QString& text, int sentenceIndex);
    void onRecognizeFinished(bool success, const QString& message);
    void onCheckModel();

private:
    void setupUi();
    void checkModelAndPrompt();
    QString getModelDir() const;

    // UI 控件
    QLineEdit* filePathEdit_ = nullptr;
    QPushButton* selectFileBtn_ = nullptr;
    QPushButton* startBtn_ = nullptr;
    QPushButton* saveBtn_ = nullptr;
    QPushButton* clearBtn_ = nullptr;
    QTextEdit* resultEdit_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QLabel* statusLabel_ = nullptr;

    // 状态
    QString currentWavPath_;
    RecognizeWorker* worker_ = nullptr;
    int sentenceCount_ = 0;
    bool isRecognizing_ = false;
};
