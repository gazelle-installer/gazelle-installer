#!/bin/bash

echo "========================================="
echo "UI Wrapper Library Test"
echo "========================================="
echo ""

cd "$(dirname "$0")/../.." || exit 1
test_program=./_build_/src/ui/Release/test-wrapper
if [ ! -x "$test_program" ]; then
    echo "Error: test-wrapper not built!"
    echo "Run: ./build.sh all from the repository root"
    exit 1
fi

echo "Choose test mode:"
echo "  1) GUI mode (requires X display)"
echo "  2) TUI mode (terminal only)"
echo "  3) Auto-detect"
echo ""
read -p "Enter choice (1-3): " choice

case $choice in
    1)
        echo ""
        echo "=== Running in GUI mode ==="
        "$test_program" --gui
        ;;
    2)
        echo ""
        echo "=== Running in TUI mode ==="
        "$test_program" --tui
        ;;
    3)
        echo ""
        echo "=== Auto-detecting mode ==="
        "$test_program"
        ;;
    *)
        echo "Invalid choice"
        exit 1
        ;;
esac
