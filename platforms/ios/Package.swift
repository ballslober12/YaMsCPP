// swift-tools-version: 6.0

import PackageDescription

let package = Package(
    name: "YaMusicIOS",
    platforms: [
        .iOS(.v16),
    ],
    products: [
        .library(
            name: "YaMusicIOS",
            targets: ["YaMusicIOS"]
        ),
    ],
    targets: [
        .target(
            name: "YaMusicIOS"
        ),
    ]
)
