//
//  QRScannerView.swift
//  cavedivingapp
//
//  AVFoundation-based QR scanner exposed as a SwiftUI view.
//  Emits the decoded string (expected to be a ws:// or wss:// URL).
//

import SwiftUI
import AVFoundation
import AudioToolbox

struct QRScannerView: UIViewControllerRepresentable {
    let onScanned: (String) -> Void
    let onError: (String) -> Void

    func makeCoordinator() -> Coordinator { Coordinator(onScanned: onScanned) }

    func makeUIViewController(context: Context) -> QRScannerViewController {
        let vc = QRScannerViewController()
        vc.delegate = context.coordinator
        vc.onError = onError
        return vc
    }

    func updateUIViewController(_ uiViewController: QRScannerViewController, context: Context) {}

    final class Coordinator: NSObject, QRScannerViewControllerDelegate {
        let onScanned: (String) -> Void
        init(onScanned: @escaping (String) -> Void) { self.onScanned = onScanned }
        func scanner(_ vc: QRScannerViewController, didDecode string: String) {
            onScanned(string)
        }
    }
}

protocol QRScannerViewControllerDelegate: AnyObject {
    func scanner(_ vc: QRScannerViewController, didDecode string: String)
}

final class QRScannerViewController: UIViewController, AVCaptureMetadataOutputObjectsDelegate {
    weak var delegate: QRScannerViewControllerDelegate?
    var onError: ((String) -> Void)?

    private let session = AVCaptureSession()
    private var previewLayer: AVCaptureVideoPreviewLayer?
    private var hasReported = false

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black
        requestCameraAndStart()
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        previewLayer?.frame = view.bounds
        updateOrientation()
    }

    override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        stop()
    }

    private func requestCameraAndStart() {
        let status = AVCaptureDevice.authorizationStatus(for: .video)
        switch status {
        case .authorized:
            configureSession()
        case .notDetermined:
            AVCaptureDevice.requestAccess(for: .video) { [weak self] ok in
                DispatchQueue.main.async {
                    if ok { self?.configureSession() }
                    else  { self?.onError?("Camera access denied") }
                }
            }
        default:
            onError?("Camera access denied — enable in Settings → DiveSensor")
        }
    }

    private func configureSession() {
        guard let device = AVCaptureDevice.default(for: .video),
              let input = try? AVCaptureDeviceInput(device: device) else {
            onError?("No camera available on this device")
            return
        }
        session.beginConfiguration()
        if session.canAddInput(input) { session.addInput(input) }

        let output = AVCaptureMetadataOutput()
        if session.canAddOutput(output) { session.addOutput(output) }
        output.metadataObjectTypes = [.qr]
        output.setMetadataObjectsDelegate(self, queue: DispatchQueue.main)
        session.commitConfiguration()

        let layer = AVCaptureVideoPreviewLayer(session: session)
        layer.videoGravity = .resizeAspectFill
        layer.frame = view.bounds
        view.layer.insertSublayer(layer, at: 0)
        previewLayer = layer
        updateOrientation()

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            self?.session.startRunning()
        }
    }

    private func updateOrientation() {
        guard let connection = previewLayer?.connection else { return }
        let scene = view.window?.windowScene
        let interfaceOrientation = scene?.interfaceOrientation ?? .landscapeRight
        let angle: CGFloat = {
            switch interfaceOrientation {
            case .portrait:           return 90
            case .portraitUpsideDown: return 270
            case .landscapeLeft:      return 180
            case .landscapeRight:     return 0
            default:                  return 0
            }
        }()
        if connection.isVideoRotationAngleSupported(angle) {
            connection.videoRotationAngle = angle
        }
    }

    private func stop() {
        if session.isRunning {
            DispatchQueue.global(qos: .userInitiated).async { [weak self] in
                self?.session.stopRunning()
            }
        }
    }

    func metadataOutput(_ output: AVCaptureMetadataOutput,
                        didOutput metadataObjects: [AVMetadataObject],
                        from connection: AVCaptureConnection) {
        guard !hasReported else { return }
        for obj in metadataObjects {
            if let mr = obj as? AVMetadataMachineReadableCodeObject,
               mr.type == .qr,
               let s = mr.stringValue {
                hasReported = true
                AudioServicesPlaySystemSound(1113)  // subtle "scanned" click
                stop()
                delegate?.scanner(self, didDecode: s)
                return
            }
        }
    }
}
