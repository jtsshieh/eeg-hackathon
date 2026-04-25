//
//  CompanionClient.swift
//  cavedivingapp
//
//  WebSocket client that the phone uses to talk to the DiveSensor server.
//  Owns a URLSessionWebSocketTask plus the app-wide "where should I be in
//  the UI" state (paired or not, HUD URL, last error).
//

import Foundation
import Combine

@MainActor
final class CompanionClient: ObservableObject {
    enum State: Equatable {
        case idle
        case connecting
        case connected
        case disconnected(String?)  // reason
    }

    @Published private(set) var state: State = .idle
    @Published private(set) var pairWsUrl: URL? = nil
    @Published private(set) var hudUrl: URL? = nil

    private var task: URLSessionWebSocketTask?
    private var session: URLSession?
    private var reconnectTask: Task<Void, Never>?
    private var reconnectAttempts = 0

    private let haptics: HapticsController
    private let audio: AudioController

    init(haptics: HapticsController, audio: AudioController) {
        self.haptics = haptics
        self.audio   = audio
    }

    func connect(to url: URL) {
        disconnect(reason: nil)
        pairWsUrl = url
        hudUrl = Self.deriveHudUrl(from: url)
        state = .connecting
        reconnectAttempts = 0
        openSocket(url: url)
    }

    func disconnect(reason: String?) {
        reconnectTask?.cancel()
        reconnectTask = nil
        task?.cancel(with: .goingAway, reason: nil)
        task = nil
        session?.invalidateAndCancel()
        session = nil
        if state != .idle {
            state = .disconnected(reason)
        }
    }

    /// Forget pairing entirely and return to the pair screen.
    func unpair() {
        disconnect(reason: nil)
        pairWsUrl = nil
        hudUrl = nil
        state = .idle
    }

    // MARK: - Internal plumbing

    private func openSocket(url: URL) {
        let config = URLSessionConfiguration.default
        config.waitsForConnectivity = false
        config.timeoutIntervalForRequest = 10
        let session = URLSession(configuration: config)
        self.session = session

        let task = session.webSocketTask(with: url)
        self.task = task
        task.resume()

        // Announce ourselves so the server log shows a named client.
        let hello = #"{"type":"hello","client":"ios-companion"}"#
        task.send(.string(hello)) { _ in }

        // Probe for open by sending a ping.
        task.sendPing { [weak self] err in
            Task { @MainActor in
                guard let self, self.task === task else { return }
                if let err {
                    self.handleDrop(reason: "ping failed: \(err.localizedDescription)")
                } else {
                    self.state = .connected
                    self.reconnectAttempts = 0
                }
            }
        }

        receiveLoop(task: task)
    }

    private func receiveLoop(task: URLSessionWebSocketTask) {
        task.receive { [weak self] result in
            guard let self else { return }
            Task { @MainActor in
                guard self.task === task else { return }
                switch result {
                case .failure(let err):
                    self.handleDrop(reason: err.localizedDescription)
                case .success(let message):
                    self.handleIncoming(message)
                    self.receiveLoop(task: task)
                }
            }
        }
    }

    private func handleIncoming(_ message: URLSessionWebSocketTask.Message) {
        let data: Data
        switch message {
        case .string(let s): data = Data(s.utf8)
        case .data(let d):   data = d
        @unknown default:    return
        }
        guard let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        guard let type = obj["type"] as? String else { return }

        switch type {
        case "display":
            if let s = obj["url"] as? String, let u = URL(string: s) {
                hudUrl = u
            }
        case "haptic":
            let pattern = (obj["pattern"] as? String) ?? "tap"
            let intensity = (obj["intensity"] as? Double).map(Float.init) ?? 0.7
            let sharpness = (obj["sharpness"] as? Double).map(Float.init) ?? 0.5
            haptics.play(pattern: pattern, intensity: intensity, sharpness: sharpness)
        case "audio":
            let action = (obj["action"] as? String) ?? "play"
            if action == "stop" {
                audio.stop()
            } else {
                let urlStr = obj["url"] as? String
                let loop = (obj["loop"] as? Bool) ?? false
                let volume = (obj["volume"] as? Double).map(Float.init) ?? 1.0
                let id = obj["id"] as? String
                audio.play(urlString: urlStr, fallbackId: id, loop: loop, volume: volume)
            }
        default:
            break
        }
    }

    private func handleDrop(reason: String) {
        guard state != .idle else { return }
        state = .disconnected(reason)
        task = nil
        session?.invalidateAndCancel()
        session = nil
        scheduleReconnect()
    }

    private func scheduleReconnect() {
        guard let url = pairWsUrl else { return }
        reconnectAttempts += 1
        let delay = min(10.0, pow(1.6, Double(min(reconnectAttempts, 6))))
        reconnectTask?.cancel()
        reconnectTask = Task { [weak self] in
            try? await Task.sleep(nanoseconds: UInt64(delay * 1_000_000_000))
            guard let self else { return }
            await MainActor.run {
                if self.pairWsUrl != nil {
                    self.state = .connecting
                    self.openSocket(url: url)
                }
            }
        }
    }

    static func deriveHudUrl(from wsUrl: URL) -> URL? {
        guard var comps = URLComponents(url: wsUrl, resolvingAgainstBaseURL: false) else { return nil }
        comps.scheme = (comps.scheme == "wss") ? "https" : "http"
        comps.path = "/hud"
        comps.query = nil
        comps.fragment = nil
        return comps.url
    }
}
