import SwiftUI

struct ContentView: View {
    @StateObject private var viewModel = ASRViewModel()
    
    var body: some View {
        NavigationView {
            VStack(spacing: 0) {
                // 状态栏
                statusBar
                
                Divider()
                
                // 结果显示区
                resultScrollView
                
                Divider()
                
                // 底部控制区
                controlPanel
            }
            .navigationTitle("语音转文字")
            .navigationBarTitleDisplayMode(.inline)
        }
        .onAppear {
            viewModel.checkAndPrepareModel()
        }
    }
    
    // MARK: - 状态栏
    @ViewBuilder
    private var statusBar: some View {
        HStack {
            statusIcon
            Text(statusText)
                .font(.subheadline)
                .foregroundColor(statusColor)
            Spacer()
            if case .downloading(let progress) = viewModel.state {
                ProgressView(value: progress)
                    .progressViewStyle(LinearProgressViewStyle())
                    .frame(width: 100)
            }
        }
        .padding()
        .background(Color(.systemBackground))
    }
    
    @ViewBuilder
    private var statusIcon: some View {
        switch viewModel.state {
        case .ready, .finished:
            Image(systemName: "checkmark.circle.fill")
                .foregroundColor(.green)
        case .recording:
            Image(systemName: "mic.circle.fill")
                .foregroundColor(.red)
                .symbolEffect(.pulse)
        case .error:
            Image(systemName: "exclamationmark.triangle.fill")
                .foregroundColor(.orange)
        case .downloading, .loadingModel, .recognizing:
            ProgressView()
                .scaleEffect(0.8)
        case .idle:
            Image(systemName: "circle")
                .foregroundColor(.gray)
        }
    }
    
    private var statusText: String {
        switch viewModel.state {
        case .idle: return "等待中"
        case .downloading(let progress): return String(format: "下载模型 %.0f%%", progress * 100)
        case .loadingModel: return "加载模型..."
        case .ready: return "就绪"
        case .recording: return "录音中..."
        case .recognizing: return "识别中..."
        case .finished: return "已完成"
        case .error(let msg): return msg
        }
    }
    
    private var statusColor: Color {
        switch viewModel.state {
        case .ready, .finished: return .primary
        case .recording: return .red
        case .error: return .orange
        default: return .secondary
        }
    }
    
    // MARK: - 结果显示区
    @ViewBuilder
    private var resultScrollView: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 12) {
                if !viewModel.recognizedText.isEmpty {
                    Text(viewModel.recognizedText)
                        .font(.body)
                        .lineSpacing(4)
                        .frame(maxWidth: .infinity, alignment: .leading)
                } else if !viewModel.currentSentence.isEmpty {
                    Text(viewModel.currentSentence)
                        .font(.body)
                        .foregroundColor(.secondary)
                        .frame(maxWidth: .infinity, alignment: .leading)
                } else {
                    Text("识别结果将显示在这里...")
                        .font(.body)
                        .foregroundColor(.tertiary)
                        .frame(maxWidth: .infinity, alignment: .center)
                        .padding(.top, 100)
                }
            }
            .padding()
        }
        .background(Color(.secondarySystemBackground))
    }
    
    // MARK: - 底部控制区
    @ViewBuilder
    private var controlPanel: some View {
        HStack(spacing: 20) {
            // 清空按钮
            Button(action: { viewModel.clearResults() }) {
                Image(systemName: "xmark.circle.fill")
                    .font(.title2)
                    .foregroundColor(.secondary)
            }
            .disabled(viewModel.recognizedText.isEmpty && viewModel.currentSentence.isEmpty)
            
            // 录音/停止按钮
            Button(action: { viewModel.toggleRecording() }) {
                ZStack {
                    Circle()
                        .fill(viewModel.state == .recording ? Color.red : Color.blue)
                        .frame(width: 72, height: 72)
                    
                    Image(systemName: viewModel.state == .recording ? "stop.fill" : "mic.fill")
                        .font(.title)
                        .foregroundColor(.white)
                }
            }
            .disabled(!canRecord)
            
            // 复制按钮
            Button(action: { UIPasteboard.general.string = viewModel.recognizedText }) {
                Image(systemName: "doc.on.doc")
                    .font(.title2)
                    .foregroundColor(.secondary)
            }
            .disabled(viewModel.recognizedText.isEmpty)
        }
        .padding(.vertical, 16)
        .background(Color(.systemBackground))
    }
    
    private var canRecord: Bool {
        switch viewModel.state {
        case .ready, .recording, .finished:
            return true
        default:
            return false
        }
    }
}

// MARK: - Preview
struct ContentView_Previews: PreviewProvider {
    static var previews: some View {
        ContentView()
    }
}
