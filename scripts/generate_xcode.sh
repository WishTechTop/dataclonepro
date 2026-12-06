#!/bin/bash

echo "========================================"
echo "DataClonePro - Xcode Project Generator"
echo "========================================"

if ! command -v cmake &> /dev/null; then
    echo "ERROR: CMake not found"
    echo "Please install CMake: brew install cmake"
    exit 1
fi

CMAKE_ARGS="-G Xcode -B build/xcode -S ."

if [ -z "$Qt6_DIR" ]; then
    QT_CANDIDATES=(
        "$HOME/Qt/6.*/macos/lib/cmake/Qt6"
        "/usr/local/opt/qt@6/lib/cmake/Qt6"
        "/opt/homebrew/opt/qt@6/lib/cmake/Qt6"
    )
    for candidate in "${QT_CANDIDATES[@]}"; do
        expanded=$(ls -d $candidate 2>/dev/null | sort -V | tail -1)
        if [ -n "$expanded" ] && [ -d "$expanded" ]; then
            export Qt6_DIR="$expanded"
            echo "Auto-detected Qt6_DIR: $Qt6_DIR"
            break
        fi
    done
    if [ -z "$Qt6_DIR" ]; then
        echo "WARNING: Qt6_DIR not set and could not be auto-detected"
        echo "Please set Qt6_DIR, e.g.: export Qt6_DIR=$HOME/Qt/6.10.2/macos/lib/cmake/Qt6"
    fi
fi

if [ -z "$OPENSSL_ROOT_DIR" ]; then
    if [ -d "/opt/homebrew/opt/openssl@3" ]; then
        export OPENSSL_ROOT_DIR="/opt/homebrew/opt/openssl@3"
        echo "Auto-detected OPENSSL_ROOT_DIR: $OPENSSL_ROOT_DIR"
    elif [ -d "/usr/local/opt/openssl@3" ]; then
        export OPENSSL_ROOT_DIR="/usr/local/opt/openssl@3"
        echo "Auto-detected OPENSSL_ROOT_DIR: $OPENSSL_ROOT_DIR"
    else
        echo "WARNING: OpenSSL with arm64 support not found in Homebrew"
        echo "Please install: brew install openssl@3"
        echo "Or set OPENSSL_ROOT_DIR manually"
    fi
fi

mkdir -p build/xcode

echo ""
echo "Generating Xcode project..."
cmake $CMAKE_ARGS

if [ $? -ne 0 ]; then
    echo ""
    echo "ERROR: CMake configuration failed"
    exit 1
fi

echo ""
echo "========================================"
echo "Xcode project generated successfully!"
echo ""
echo "Project file: build/xcode/DataClonePro.xcodeproj"
echo ""
echo "To open in Xcode:"
echo "  open build/xcode/DataClonePro.xcodeproj"
echo "========================================"
