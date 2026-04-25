//
//  AudioController.swift
//  cavedivingapp
//
//  Plays audio assets on command from the server. Supports remote URLs and
//  a synthesized fallback so "alarm" works out of the box without bundled
//  assets.
//

import Foundation
import Combine
import AVFoundation

@MainActor
final class AudioController: NSObject, ObservableObject {
    nonisolated let objectWillChange = ObservableObjectPublisher()

    private var player: AVAudioPlayer?
    private var remoteTask: URLSessionDataTask?

    override init() {
        super.init()
        configureSession()
    }

    private func configureSession() {
        #if os(iOS)
        do {
            try AVAudioSession.sharedInstance().setCategory(.playback, mode: .default, options: [.duckOthers])
            try AVAudioSession.sharedInstance().setActive(true)
        } catch {
            print("[audio] session config failed: \(error)")
        }
        #endif
    }

    func play(urlString: String?, fallbackId: String?, loop: Bool, volume: Float) {
        stop()

        if let s = urlString, let url = URL(string: s) {
            loadAndPlay(url: url, loop: loop, volume: volume, fallbackId: fallbackId)
        } else if let id = fallbackId {
            playBuiltIn(id: id, loop: loop, volume: volume)
        }
    }

    func stop() {
        player?.stop()
        player = nil
        remoteTask?.cancel()
        remoteTask = nil
    }

    // MARK: - Loading

    private func loadAndPlay(url: URL, loop: Bool, volume: Float, fallbackId: String?) {
        if url.isFileURL {
            startPlayer(url: url, loop: loop, volume: volume)
            return
        }
        remoteTask = URLSession.shared.dataTask(with: url) { [weak self] data, _, err in
            Task { @MainActor in
                guard let self else { return }
                if let data, err == nil {
                    self.startPlayer(data: data, loop: loop, volume: volume)
                } else if let id = fallbackId {
                    self.playBuiltIn(id: id, loop: loop, volume: volume)
                }
            }
        }
        remoteTask?.resume()
    }

    private func startPlayer(url: URL, loop: Bool, volume: Float) {
        do {
            let p = try AVAudioPlayer(contentsOf: url)
            p.numberOfLoops = loop ? -1 : 0
            p.volume = max(0, min(1, volume))
            p.prepareToPlay()
            p.play()
            player = p
        } catch {
            print("[audio] file play failed: \(error)")
        }
    }

    private func startPlayer(data: Data, loop: Bool, volume: Float) {
        do {
            let p = try AVAudioPlayer(data: data)
            p.numberOfLoops = loop ? -1 : 0
            p.volume = max(0, min(1, volume))
            p.prepareToPlay()
            p.play()
            player = p
        } catch {
            print("[audio] data play failed: \(error)")
        }
    }

    // MARK: - Built-in synthesized fallback

    private func playBuiltIn(id: String, loop: Bool, volume: Float) {
        switch id {
        case "alarm":
            playSynth(beepHz: 880, offHz: 0, beepSec: 0.15, gapSec: 0.12, repeats: loop ? 0 : 8, loop: loop, volume: volume)
        case "chime":
            playSynth(beepHz: 660, offHz: 0, beepSec: 0.25, gapSec: 0.15, repeats: 2, loop: false, volume: volume)
        default:
            break
        }
    }

    /// Render a short PCM buffer of alternating tone+silence and play it
    /// (optionally looping) via AVAudioPlayer. `repeats=0` + loop=true -> ring
    /// forever. `repeats=N` + loop=false -> play the pattern N times and stop.
    private func playSynth(beepHz: Double, offHz: Double, beepSec: Double, gapSec: Double,
                           repeats: Int, loop: Bool, volume: Float) {
        let sampleRate = 44100.0
        let channels = 1
        let beepN = Int(beepSec * sampleRate)
        let gapN  = Int(gapSec  * sampleRate)
        let cycleN = beepN + gapN
        let totalCycles = loop ? 1 : max(1, repeats)
        let totalN = totalCycles * cycleN

        var samples = [Int16](repeating: 0, count: totalN * channels)
        let amp: Double = 0.6 * 32767
        for c in 0..<totalCycles {
            let base = c * cycleN
            for n in 0..<beepN {
                let t = Double(n) / sampleRate
                let env = smoothEnvelope(Double(n), total: Double(beepN))
                let s = sin(2 * .pi * beepHz * t) * amp * env
                samples[base + n] = Int16(max(-32767, min(32767, s)))
            }
            if offHz > 0 {
                for n in 0..<gapN {
                    let t = Double(n) / sampleRate
                    let env = smoothEnvelope(Double(n), total: Double(gapN))
                    let s = sin(2 * .pi * offHz * t) * amp * env
                    samples[base + beepN + n] = Int16(max(-32767, min(32767, s)))
                }
            }
        }

        guard let wav = Self.encodeWAV(samples: samples, sampleRate: Int(sampleRate), channels: channels) else { return }
        do {
            let p = try AVAudioPlayer(data: wav)
            p.numberOfLoops = loop ? -1 : 0
            p.volume = max(0, min(1, volume))
            p.prepareToPlay()
            p.play()
            player = p
        } catch {
            print("[audio] synth play failed: \(error)")
        }
    }

    private func smoothEnvelope(_ n: Double, total: Double) -> Double {
        // Quick attack/release to avoid clicks.
        let edge = min(total * 0.1, 200)
        if n < edge { return n / edge }
        if n > total - edge { return max(0, (total - n) / edge) }
        return 1
    }

    private static func encodeWAV(samples: [Int16], sampleRate: Int, channels: Int) -> Data? {
        let byteRate = sampleRate * channels * 2
        let blockAlign = channels * 2
        let dataSize = samples.count * 2
        var data = Data()
        func appendLE<T: FixedWidthInteger>(_ v: T) {
            var x = v.littleEndian
            withUnsafeBytes(of: &x) { data.append(contentsOf: $0) }
        }
        data.append("RIFF".data(using: .ascii)!)
        appendLE(UInt32(36 + dataSize))
        data.append("WAVE".data(using: .ascii)!)
        data.append("fmt ".data(using: .ascii)!)
        appendLE(UInt32(16))            // fmt chunk size
        appendLE(UInt16(1))             // PCM
        appendLE(UInt16(channels))
        appendLE(UInt32(sampleRate))
        appendLE(UInt32(byteRate))
        appendLE(UInt16(blockAlign))
        appendLE(UInt16(16))            // bits per sample
        data.append("data".data(using: .ascii)!)
        appendLE(UInt32(dataSize))
        samples.withUnsafeBytes { raw in
            data.append(contentsOf: raw)
        }
        return data
    }
}
