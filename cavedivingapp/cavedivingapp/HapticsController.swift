//
//  HapticsController.swift
//  cavedivingapp
//
//  CoreHaptics wrapper with a few named patterns the server can trigger.
//  Falls back silently if the device does not support haptics (iPad, sim).
//

import Foundation
import Combine
import CoreHaptics
import UIKit

@MainActor
final class HapticsController: ObservableObject {
    nonisolated let objectWillChange = ObservableObjectPublisher()

    private var engine: CHHapticEngine?
    private let supportsHaptics: Bool

    init() {
        supportsHaptics = CHHapticEngine.capabilitiesForHardware().supportsHaptics
        if supportsHaptics { startEngine() }
    }

    private func startEngine() {
        do {
            let engine = try CHHapticEngine()
            engine.resetHandler = { [weak self] in
                Task { @MainActor in self?.startEngine() }
            }
            engine.stoppedHandler = { _ in /* auto-restart on next play */ }
            try engine.start()
            self.engine = engine
        } catch {
            print("[haptics] engine start failed: \(error)")
        }
    }

    func play(pattern name: String, intensity: Float, sharpness: Float) {
        guard supportsHaptics else {
            playImpactFallback(pattern: name)
            return
        }

        do {
            if engine == nil { startEngine() }
            try engine?.start()
            let (events, parameters) = makePattern(pattern: name, intensity: intensity, sharpness: sharpness)
            let chPattern = try CHHapticPattern(events: events, parameterCurves: parameters)
            let player = try engine?.makePlayer(with: chPattern)
            try player?.start(atTime: CHHapticTimeImmediate)
        } catch {
            print("[haptics] play failed: \(error)")
        }
    }

    private func playImpactFallback(pattern name: String) {
        switch name {
        case "alarm", "critical":
            let gen = UIImpactFeedbackGenerator(style: .heavy)
            gen.prepare()
            let count = name == "alarm" ? 12 : 8
            let step  = name == "alarm" ? 0.10 : 0.06
            for n in 0..<count {
                DispatchQueue.main.asyncAfter(deadline: .now() + Double(n) * step) {
                    gen.impactOccurred(intensity: 1.0)
                }
            }
        case "warn":
            let gen = UIImpactFeedbackGenerator(style: .medium)
            gen.prepare()
            for n in 0..<4 {
                DispatchQueue.main.asyncAfter(deadline: .now() + Double(n) * 0.08) {
                    gen.impactOccurred(intensity: 1.0)
                }
            }
        default:
            UIImpactFeedbackGenerator(style: .heavy).impactOccurred(intensity: 1.0)
        }
    }

    private func makePattern(pattern: String, intensity: Float, sharpness: Float)
        -> ([CHHapticEvent], [CHHapticParameterCurve])
    {
        let baseI = max(0, min(1, intensity))
        let baseS = max(0, min(1, sharpness))

        switch pattern {
        case "critical":
            // Two volleys of sharp snaps bracketing a heavy sustained tail.
            // ~1.05s total, full-intensity throughout.
            var events: [CHHapticEvent] = []
            for n in 0..<5 {
                events.append(transient(at: Double(n) * 0.05, intensity: 1.0, sharpness: 1.0))
            }
            events.append(continuousEvent(at: 0.30, duration: 0.45, intensity: 1.0, sharpness: 0.7))
            for n in 0..<4 {
                events.append(transient(at: 0.80 + Double(n) * 0.06, intensity: 1.0, sharpness: 1.0))
            }
            // Pulsing intensity envelope on the sustain so it doesn't feel flat.
            let curve = CHHapticParameterCurve(
                parameterID: .hapticIntensityControl,
                controlPoints: [
                    .init(relativeTime: 0.30, value: 1.0),
                    .init(relativeTime: 0.45, value: 0.65),
                    .init(relativeTime: 0.60, value: 1.0),
                ],
                relativeTime: 0
            )
            return (events, [curve])

        case "warn":
            // Rising-intensity 5-transient burst, ~520ms — assertive but short.
            let events = (0..<5).map { n -> CHHapticEvent in
                let i = Float(min(1.0, 0.65 + 0.10 * Double(n)))
                return transient(at: Double(n) * 0.10, intensity: i, sharpness: 0.95)
            }
            return (events, [])

        case "alarm":
            // Long sustained rumble plus a steady stream of sharp snaps over ~2.4s.
            // Use this for "you are about to die" moments.
            var events: [CHHapticEvent] = [
                continuousEvent(at: 0,    duration: 1.2, intensity: 1.0, sharpness: 0.4),
                continuousEvent(at: 1.25, duration: 1.1, intensity: 1.0, sharpness: 0.6),
            ]
            for n in 0..<16 {
                events.append(transient(at: Double(n) * 0.15, intensity: 1.0, sharpness: 1.0))
            }
            // Throbbing intensity envelope.
            let curve = CHHapticParameterCurve(
                parameterID: .hapticIntensityControl,
                controlPoints: [
                    .init(relativeTime: 0.00, value: 1.0),
                    .init(relativeTime: 0.40, value: 0.55),
                    .init(relativeTime: 0.80, value: 1.0),
                    .init(relativeTime: 1.60, value: 0.55),
                    .init(relativeTime: 2.20, value: 1.0),
                ],
                relativeTime: 0
            )
            return (events, [curve])

        case "tap":
            fallthrough
        default:
            // Single hard click — punchier than a UIImpact light.
            return ([transient(at: 0, intensity: max(0.85, baseI), sharpness: max(0.85, baseS))], [])
        }
    }

    private func transient(at t: TimeInterval, intensity: Float, sharpness: Float) -> CHHapticEvent {
        CHHapticEvent(
            eventType: .hapticTransient,
            parameters: [
                .init(parameterID: .hapticIntensity, value: intensity),
                .init(parameterID: .hapticSharpness, value: sharpness),
            ],
            relativeTime: t
        )
    }

    private func continuousEvent(at t: TimeInterval, duration: TimeInterval, intensity: Float, sharpness: Float) -> CHHapticEvent {
        CHHapticEvent(
            eventType: .hapticContinuous,
            parameters: [
                .init(parameterID: .hapticIntensity, value: intensity),
                .init(parameterID: .hapticSharpness, value: sharpness),
            ],
            relativeTime: t,
            duration: duration
        )
    }
}
