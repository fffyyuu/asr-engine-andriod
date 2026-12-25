import SwiftUI
import AVFoundation

// MARK: - 识别状态
enum ASRState: Equatable {
    case idle
    case downloading(progress: Double)
    case loadingModel
    case ready
    case recording
    case recognizing
    case finished
    case error(String)
}

// MARK: - ViewModel
@MainActor
class ASRViewModel: NSObject, ObservableObject {
    @Published var state: ASRState = .idle
    @Published var recognizedText: String = ""
    @Published var currentSentence: String = ""
    @Published var sentenceCount: Int = 0
    
    private let bridge = ASRBridge.sharedInstance()
    private var audioEngine: AVAudioEngine?
    private let modelURL = URL(string: "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-sense-voice-small-2024-08-19.tar.bz2")!
    
    override init() {
        super.init()
        bridge.delegate = self
    }
    
    // MARK: - 模型管理
    
    func checkAndPrepareModel() {
        let cacheDir = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first!
        let modelDir = cacheDir.appendingPathComponent("asr_models/sherpa-onnx-sense-voice-small")
        
        if FileManager.default.fileExists(atPath: modelDir.path) {
            // 模型已存在，直接初始化
            loadModel(modelDir: modelDir.path)
        } else {
            // 需要下载模型
            state = .downloading(progress: 0)
            downloadModel(to: modelDir)
        }
    }
    
    private func downloadModel(to modelDir: URL) {
        let task = URLSession.shared.downloadTask(with: modelURL) { [weak self] tempURL, response, error in
            guard let self = self else { return }
            
            if let error = error {
                DispatchQueue.main.async {
                    self.state = .error("下载失败: \(error.localizedDescription)")
                }
                return
            }
            
            guard let tempURL = tempURL else {
                DispatchQueue.main.async {
                    self.state = .error("下载文件缺失")
                }
                return
            }
            
            // 解压逻辑（简化，实际需调用 tar/bz2 解压）
            do {
                let parentDir = modelDir.deletingLastPathComponent()
                try FileManager.default.createDirectory(at: parentDir, withIntermediateDirectories: true)
                // 这里应该调用解压库，暂用移动文件占位
                let destArchive = parentDir.appendingPathComponent("model.tar.bz2")
                try FileManager.default.moveItem(at: tempURL, to: destArchive)
                
                DispatchQueue.main.async {
                    self.state = .error("请手动解压 \(destArchive.path) 到 \(modelDir.path)")
                }
            } catch {
                DispatchQueue.main.async {
                    self.state = .error("文件处理失败: \(error.localizedDescription)")
                }
            }
        }
        
        task.resume()
    }
    
    private func loadModel(modelDir: String) {
        state = .loadingModel
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let success = self?.bridge.initialize(withModelDir: modelDir) ?? false
            DispatchQueue.main.async {
                if success {
                    self?.state = .ready
                } else {
                    self?.state = .error("模型加载失败")
                }
            }
        }
    }
    
    // MARK: - 录音与识别
    
    func toggleRecording() {
        switch state {
        case .ready:
            startRecording()
        case .recording:
            stopRecording()
        default:
            break
        }
    }
    
    private func startRecording() {
        guard state == .ready else { return }
        
        let engine = AVAudioEngine()
        audioEngine = engine
        
        let inputNode = engine.inputNode
        let recordingFormat = AVAudioFormat(commonFormat: .pcmFormatFloat32,
                                            sampleRate: 16000,
                                            channels: 1,
                                            interleaved: false)!
        
        inputNode.installTap(onBus: 0,
                             bufferSize: 1024,
                             format: recordingFormat) { [weak self] buffer, _ in
            guard let self = self, self.state == .recording else { return }
            
            let channelData = buffer.floatChannelData![0]
            let frameLength = Int(buffer.frameLength)
            let data = Data(bytes: channelData, count: frameLength * MemoryLayout<Float>.size)
            
            self.bridge.acceptFloatWaveform(data as NSData, sampleRate: 16000)
        }
        
        do {
            try engine.start()
            state = .recording
            recognizedText = ""
            currentSentence = ""
            sentenceCount = 0
        } catch {
            state = .error("录音启动失败: \(error.localizedDescription)")
        }
    }
    
    private func stopRecording() {
        audioEngine?.stop()
        audioEngine?.inputNode.removeTap(onBus: 0)
        audioEngine = nil
        
        state = .recognizing
        bridge.inputFinished()
        state = .finished
    }
    
    func clearResults() {
        recognizedText = ""
        currentSentence = ""
        sentenceCount = 0
        if case .finished = state {
            state = .ready
        }
    }
}

// MARK: - ASRBridgeDelegate
extension ASRViewModel: ASRBridgeDelegate {
    nonisolated func asrBridge(_ bridge: ASRBridge, didRecognizeSentence text: String, sentenceIndex: Int) {
        Task { @MainActor in
            self.currentSentence = text
            self.sentenceCount = sentenceIndex
            if self.recognizedText.isEmpty {
                self.recognizedText = text
            } else {
                self.recognizedText += "\n" + text
            }
        }
    }
    
    nonisolated func asrBridge(_ bridge: ASRBridge, didUpdatePartialResult text: String) {
        Task { @MainActor in
            self.currentSentence = text
        }
    }
    
    nonisolated func asrBridge(_ bridge: ASRBridge, didFailWithError errorMessage: String) {
        Task { @MainActor in
            self.state = .error(errorMessage)
        }
    }
    
    nonisolated func asrBridgeDidFinish(_ bridge: ASRBridge) {
        Task { @MainActor in
            self.state = .finished
        }
    }
}
