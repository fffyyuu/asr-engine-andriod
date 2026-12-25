#include "main_window.h"

#include <QApplication>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWidget>

#include "asr_core/engine.h"
#include "asr_core/model_manager.h"

#include <fstream>
#include <vector>
#include <chrono>

// ==================== RecognizeWorker ====================

RecognizeWorker::RecognizeWorker(const QString& wavPath, const QString& modelDir, QObject* parent)
    : QThread(parent), wavPath_(wavPath), modelDir_(modelDir) {}

RecognizeWorker::~RecognizeWorker() {
    stop();
    wait(5000);
}

void RecognizeWorker::stop() {
    shouldStop_.store(true);
}

void RecognizeWorker::run() {
    using namespace asr;

    // 初始化引擎
    Engine::Config config;
    config.model_dir = modelDir_.toStdString();
    config.language = "zh";
    config.use_itn = true;
    config.sample_rate = 16000;
    config.num_threads = 4;

    Engine engine(config);
    if (!engine.IsReady()) {
        emit finished(false, "引擎初始化失败，请检查模型文件");
        return;
    }

    // 读取 WAV 文件
    std::ifstream wav(wavPath_.toStdString(), std::ios::binary);
    if (!wav) {
        emit finished(false, "无法打开音频文件");
        return;
    }

    wav.seekg(0, std::ios::end);
    size_t fileSize = wav.tellg();
    wav.seekg(0, std::ios::beg);

    // 跳过 WAV 头部（简化处理：假设标准 44 字节头部）
    char header[44];
    wav.read(header, 44);
    size_t dataSize = fileSize - 44;
    size_t totalSamples = dataSize / sizeof(int16_t);

    if (totalSamples == 0) {
        emit finished(false, "音频文件为空");
        return;
    }

    emit progressUpdated(0, "开始识别...");

    constexpr size_t CHUNK_SAMPLES = 16000;  // 每次送入 1 秒音频
    std::vector<int16_t> buffer(CHUNK_SAMPLES);
    size_t processedSamples = 0;
    int sentenceIndex = 0;
    auto startTime = std::chrono::high_resolution_clock::now();

    while (!shouldStop_.load() && wav.good()) {
        wav.read(reinterpret_cast<char*>(buffer.data()), buffer.size() * sizeof(int16_t));
        std::streamsize bytesRead = wav.gcount();
        if (bytesRead <= 0) break;

        size_t samplesRead = bytesRead / sizeof(int16_t);
        engine.AcceptWaveform(buffer.data(), samplesRead);
        processedSamples += samplesRead;

        // 检查端点
        if (engine.IsEndpoint()) {
            Engine::Result result = engine.FinalizeStream();
            if (!result.text.empty()) {
                emit sentenceResult(QString::fromStdString(result.text), ++sentenceIndex);
            }
        }

        // 更新进度
        int percent = static_cast<int>((processedSamples * 100) / totalSamples);
        if (percent > 100) percent = 100;

        auto now = std::chrono::high_resolution_clock::now();
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime).count();
        float elapsedSec = elapsedMs / 1000.0f;
        float audioSec = processedSamples / 16000.0f;
        float speed = (elapsedSec > 0.01f) ? (audioSec / elapsedSec) : 0.0f;

        QString status = QString("已处理 %1% | 倍速: %2x").arg(percent).arg(speed, 0, 'f', 1);
        emit progressUpdated(percent, status);
    }

    if (shouldStop_.load()) {
        emit finished(false, "识别已取消");
        return;
    }

    // 结束输入，获取最后结果
    engine.InputFinished();
    Engine::Result finalResult = engine.FinalizeStream();
    if (!finalResult.text.empty()) {
        emit sentenceResult(QString::fromStdString(finalResult.text), ++sentenceIndex);
    }

    auto endTime = std::chrono::high_resolution_clock::now();
    auto totalMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    float totalSec = totalMs / 1000.0f;
    float audioDuration = totalSamples / 16000.0f;
    float rtf = (totalSec > 0) ? (totalSec / audioDuration) : 0.0f;

    QString msg = QString("识别完成 | 句数: %1 | 耗时: %2s | RTF: %3")
                      .arg(sentenceIndex)
                      .arg(totalSec, 0, 'f', 2)
                      .arg(rtf, 0, 'f', 2);
    emit finished(true, msg);
}

// ==================== MainWindow ====================

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setupUi();
    checkModelAndPrompt();
}

MainWindow::~MainWindow() {
    if (worker_) {
        worker_->stop();
        worker_->wait(3000);
    }
}

void MainWindow::setupUi() {
    setWindowTitle("离线语音识别 - ASR Engine");
    setMinimumSize(800, 600);

    auto* centralWidget = new QWidget(this);
    setCentralWidget(centralWidget);

    auto* mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(16, 16, 16, 16);

    // === 顶部工具栏 ===
    auto* topLayout = new QHBoxLayout();

    filePathEdit_ = new QLineEdit(this);
    filePathEdit_->setPlaceholderText("请选择 WAV 音频文件...");
    filePathEdit_->setReadOnly(true);

    selectFileBtn_ = new QPushButton("选择文件", this);
    startBtn_ = new QPushButton("开始识别", this);
    saveBtn_ = new QPushButton("保存结果", this);
    clearBtn_ = new QPushButton("清空", this);

    startBtn_->setEnabled(false);
    saveBtn_->setEnabled(false);

    topLayout->addWidget(filePathEdit_, 1);
    topLayout->addWidget(selectFileBtn_);
    topLayout->addWidget(startBtn_);
    topLayout->addWidget(saveBtn_);
    topLayout->addWidget(clearBtn_);

    // === 结果显示区 ===
    resultEdit_ = new QTextEdit(this);
    resultEdit_->setPlaceholderText("识别结果将显示在这里...");
    resultEdit_->setReadOnly(true);
    QFont font("Microsoft YaHei", 12);
    resultEdit_->setFont(font);

    // === 底部状态栏 ===
    auto* bottomLayout = new QHBoxLayout();
    progressBar_ = new QProgressBar(this);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setTextVisible(true);

    statusLabel_ = new QLabel("就绪", this);
    statusLabel_->setMinimumWidth(200);

    bottomLayout->addWidget(progressBar_, 1);
    bottomLayout->addWidget(statusLabel_);

    // 组装
    mainLayout->addLayout(topLayout);
    mainLayout->addWidget(resultEdit_, 1);
    mainLayout->addLayout(bottomLayout);

    // 信号连接
    connect(selectFileBtn_, &QPushButton::clicked, this, &MainWindow::onSelectFile);
    connect(startBtn_, &QPushButton::clicked, this, &MainWindow::onStartRecognize);
    connect(saveBtn_, &QPushButton::clicked, this, &MainWindow::onSaveResult);
    connect(clearBtn_, &QPushButton::clicked, this, &MainWindow::onClearResult);
}

void MainWindow::checkModelAndPrompt() {
    QString modelDir = getModelDir();
    if (!asr::ModelManager::IsModelReady(modelDir.toStdString())) {
        QMessageBox::warning(this, "模型缺失",
            "未找到语音识别模型。\n\n"
            "请先运行下载脚本获取模型：\n"
            "python scripts/download_model.py\n\n"
            "或手动将模型解压到：\n" + modelDir);
    }
}

QString MainWindow::getModelDir() const {
    QString appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return appData + "/models/sherpa-onnx-sense-voice-small";
}

void MainWindow::onSelectFile() {
    QString path = QFileDialog::getOpenFileName(
        this,
        "选择音频文件",
        QString(),
        "WAV 文件 (*.wav);;所有文件 (*)"
    );
    if (!path.isEmpty()) {
        currentWavPath_ = path;
        filePathEdit_->setText(path);
        startBtn_->setEnabled(true);
    }
}

void MainWindow::onStartRecognize() {
    if (currentWavPath_.isEmpty()) {
        QMessageBox::warning(this, "提示", "请先选择音频文件");
        return;
    }

    QString modelDir = getModelDir();
    if (!asr::ModelManager::IsModelReady(modelDir.toStdString())) {
        QMessageBox::critical(this, "模型缺失",
            "模型文件不完整，请先下载模型。\n"
            "运行: python scripts/download_model.py");
        return;
    }

    // 清理之前的结果
    resultEdit_->clear();
    sentenceCount_ = 0;
    isRecognizing_ = true;

    // 禁用按钮
    selectFileBtn_->setEnabled(false);
    startBtn_->setEnabled(false);
    saveBtn_->setEnabled(false);
    clearBtn_->setEnabled(false);
    progressBar_->setValue(0);

    // 启动后台线程
    worker_ = new RecognizeWorker(currentWavPath_, modelDir, this);
    connect(worker_, &RecognizeWorker::progressUpdated, this, &MainWindow::onProgressUpdated);
    connect(worker_, &RecognizeWorker::sentenceResult, this, &MainWindow::onSentenceResult);
    connect(worker_, &RecognizeWorker::finished, this, &MainWindow::onRecognizeFinished);
    connect(worker_, &RecognizeWorker::finished, worker_, &QObject::deleteLater);
    worker_->start();
}

void MainWindow::onSaveResult() {
    QString path = QFileDialog::getSaveFileName(
        this,
        "保存识别结果",
        "recognition_result.txt",
        "文本文件 (*.txt);;所有文件 (*)"
    );
    if (path.isEmpty()) return;

    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        file.write(resultEdit_->toPlainText().toUtf8());
        file.close();
        statusLabel_->setText("结果已保存");
    } else {
        QMessageBox::critical(this, "错误", "无法保存文件");
    }
}

void MainWindow::onClearResult() {
    resultEdit_->clear();
    progressBar_->setValue(0);
    statusLabel_->setText("就绪");
    sentenceCount_ = 0;
}

void MainWindow::onProgressUpdated(int percent, const QString& status) {
    progressBar_->setValue(percent);
    statusLabel_->setText(status);
}

void MainWindow::onPartialResult(const QString& text) {
    // 暂不使用中间结果更新
    Q_UNUSED(text)
}

void MainWindow::onSentenceResult(const QString& text, int sentenceIndex) {
    QString line = QString("[%1] %2\n").arg(sentenceIndex).arg(text);
    resultEdit_->append(line);
}

void MainWindow::onRecognizeFinished(bool success, const QString& message) {
    isRecognizing_ = false;
    worker_ = nullptr;

    progressBar_->setValue(success ? 100 : 0);
    statusLabel_->setText(message);

    selectFileBtn_->setEnabled(true);
    startBtn_->setEnabled(!currentWavPath_.isEmpty());
    saveBtn_->setEnabled(success);
    clearBtn_->setEnabled(true);

    if (!success) {
        QMessageBox::warning(this, "识别失败", message);
    }
}

void MainWindow::onCheckModel() {
    checkModelAndPrompt();
}
