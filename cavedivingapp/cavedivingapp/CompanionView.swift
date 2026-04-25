//
//  CompanionView.swift
//  cavedivingapp
//
//  Full-screen landscape HUD: a WKWebView pointed at the server's /hud page,
//  with a compact connection overlay and a "tap three times to unpair" escape
//  hatch so the phone on an armband can be recovered without tiny buttons.
//

import SwiftUI
import WebKit

struct CompanionView: View {
    @ObservedObject var client: CompanionClient
    @State private var unpairTaps = 0
    @State private var lastTapAt = Date.distantPast

    var body: some View {
        ZStack(alignment: .topLeading) {
            Color.black.ignoresSafeArea()

            if let url = client.hudUrl {
                HudWebView(url: url)
                    .ignoresSafeArea()
            } else {
                VStack(spacing: 12) {
                    ProgressView().tint(.orange)
                    Text("WAITING FOR SERVER…")
                        .font(.system(size: 12, weight: .semibold, design: .monospaced))
                        .kerning(2)
                        .foregroundStyle(.white.opacity(0.6))
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }

            ConnectionBadge(state: client.state)
                .padding(10)
        }
        .contentShape(Rectangle())
        .onTapGesture(count: 3) {
            client.unpair()
        }
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
        .onAppear { UIApplication.shared.isIdleTimerDisabled = true }
        .onDisappear { UIApplication.shared.isIdleTimerDisabled = false }
    }
}

private struct ConnectionBadge: View {
    let state: CompanionClient.State

    var body: some View {
        HStack(spacing: 8) {
            Circle()
                .fill(color)
                .frame(width: 8, height: 8)
                .shadow(color: color, radius: 4)
            Text(label)
                .font(.system(size: 10, weight: .medium, design: .monospaced))
                .kerning(2)
                .foregroundStyle(.white.opacity(0.75))
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 6)
        .background(.black.opacity(0.45), in: Capsule())
        .overlay(Capsule().stroke(color.opacity(0.5), lineWidth: 1))
    }

    private var label: String {
        switch state {
        case .idle:         return "IDLE"
        case .connecting:   return "LINKING"
        case .connected:    return "LINK"
        case .disconnected: return "LOST"
        }
    }

    private var color: Color {
        switch state {
        case .connected:    return .green
        case .connecting:   return .orange
        case .disconnected: return .red
        case .idle:         return .gray
        }
    }
}

private struct HudWebView: UIViewRepresentable {
    let url: URL

    func makeUIView(context: Context) -> WKWebView {
        let cfg = WKWebViewConfiguration()
        cfg.allowsInlineMediaPlayback = true
        cfg.mediaTypesRequiringUserActionForPlayback = []
        let web = WKWebView(frame: .zero, configuration: cfg)
        web.scrollView.isScrollEnabled = false
        web.scrollView.bounces = false
        web.isOpaque = false
        web.backgroundColor = .black
        web.scrollView.backgroundColor = .black
        web.load(URLRequest(url: url))
        return web
    }

    func updateUIView(_ uiView: WKWebView, context: Context) {
        if uiView.url != url {
            uiView.load(URLRequest(url: url))
        }
    }
}
