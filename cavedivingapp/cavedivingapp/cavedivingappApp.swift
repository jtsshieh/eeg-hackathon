//
//  cavedivingappApp.swift
//  cavedivingapp
//

import SwiftUI

@main
struct cavedivingappApp: App {
    @StateObject private var haptics: HapticsController
    @StateObject private var audio:   AudioController
    @StateObject private var client:  CompanionClient

    init() {
        let h = HapticsController()
        let a = AudioController()
        _haptics = StateObject(wrappedValue: h)
        _audio   = StateObject(wrappedValue: a)
        _client  = StateObject(wrappedValue: CompanionClient(haptics: h, audio: a))
    }

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(client)
                .environmentObject(haptics)
                .environmentObject(audio)
        }
    }
}
