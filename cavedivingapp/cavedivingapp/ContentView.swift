//
//  ContentView.swift
//  cavedivingapp
//
//  Home screen: prompt the user to scan the QR code shown on the game host.
//  On scan, hand the URL off to the CompanionClient and flip to CompanionView.
//

import SwiftUI

struct ContentView: View {
    @EnvironmentObject var client: CompanionClient
    @State private var showScanner = false
    @State private var errorText: String? = nil

    var body: some View {
        Group {
            switch client.state {
            case .connected:
                CompanionView(client: client)
            case .connecting:
                PairProgress(message: "LINKING…") { client.unpair() }
            case .disconnected(let reason):
                PairProgress(message: reason.map { "LOST · \($0.uppercased())" } ?? "LINK LOST") {
                    client.unpair()
                }
            case .idle:
                pairHome
            }
        }
        .preferredColorScheme(.dark)
        .sheet(isPresented: $showScanner) {
            QRScannerContainer(
                onScanned: { s in
                    showScanner = false
                    handleScanned(s)
                },
                onError: { msg in
                    showScanner = false
                    errorText = msg
                }
            )
        }
    }

    private var pairHome: some View {
        ZStack {
            LinearGradient(
                colors: [Color(red: 0.02, green: 0.03, blue: 0.05), Color(red: 0.05, green: 0.07, blue: 0.10)],
                startPoint: .topLeading, endPoint: .bottomTrailing
            ).ignoresSafeArea()

            VStack(spacing: 22) {
                Text("DIVESENSOR")
                    .font(.system(size: 16, weight: .bold, design: .monospaced))
                    .kerning(8)
                    .foregroundStyle(.orange)

                Text("COMPANION")
                    .font(.system(size: 28, weight: .heavy, design: .monospaced))
                    .kerning(6)
                    .foregroundStyle(.white)

                Text("Scan the pairing QR code shown on the game host to link this device.")
                    .font(.system(size: 13, design: .monospaced))
                    .foregroundStyle(.white.opacity(0.6))
                    .multilineTextAlignment(.center)
                    .frame(maxWidth: 420)

                Button {
                    errorText = nil
                    showScanner = true
                } label: {
                    Label("SCAN PAIRING CODE", systemImage: "qrcode.viewfinder")
                        .font(.system(size: 14, weight: .semibold, design: .monospaced))
                        .kerning(2)
                        .padding(.horizontal, 22)
                        .padding(.vertical, 14)
                        .background(.orange.opacity(0.15), in: Capsule())
                        .overlay(Capsule().stroke(.orange, lineWidth: 1))
                        .foregroundStyle(.orange)
                }

                if let errorText {
                    Text(errorText)
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundStyle(.red)
                        .multilineTextAlignment(.center)
                        .padding(.horizontal, 30)
                }
            }
            .padding()
        }
    }

    private func handleScanned(_ raw: String) {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let url = URL(string: trimmed),
              let scheme = url.scheme?.lowercased(),
              scheme == "ws" || scheme == "wss" else {
            errorText = "That QR code isn't a pairing URL.\nExpected ws://host:port/companion."
            return
        }
        client.connect(to: url)
    }
}

private struct PairProgress: View {
    let message: String
    let onCancel: () -> Void

    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()
            VStack(spacing: 18) {
                ProgressView().tint(.orange).scaleEffect(1.2)
                Text(message)
                    .font(.system(size: 12, weight: .semibold, design: .monospaced))
                    .kerning(3)
                    .foregroundStyle(.white.opacity(0.7))
                Button("CANCEL", action: onCancel)
                    .font(.system(size: 11, design: .monospaced))
                    .foregroundStyle(.white.opacity(0.5))
            }
        }
        .preferredColorScheme(.dark)
    }
}

/// Wraps the scanner with an overlay target + dismiss affordance.
private struct QRScannerContainer: View {
    let onScanned: (String) -> Void
    let onError: (String) -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        ZStack(alignment: .topTrailing) {
            QRScannerView(onScanned: onScanned, onError: onError)
                .ignoresSafeArea()

            // Viewfinder reticle.
            GeometryReader { geo in
                let side = min(geo.size.width, geo.size.height) * 0.55
                Path { p in
                    let x = (geo.size.width  - side) / 2
                    let y = (geo.size.height - side) / 2
                    p.addRect(CGRect(x: x, y: y, width: side, height: side))
                }
                .stroke(.orange.opacity(0.8), lineWidth: 2)
            }
            .allowsHitTesting(false)

            Button { dismiss() } label: {
                Image(systemName: "xmark.circle.fill")
                    .font(.title)
                    .foregroundStyle(.white, .black.opacity(0.5))
                    .padding(12)
            }
        }
        .preferredColorScheme(.dark)
    }
}
