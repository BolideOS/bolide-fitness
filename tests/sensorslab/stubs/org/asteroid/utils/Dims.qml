pragma Singleton
import QtQuick 2.9

// The 320 x 360 watch screen.
QtObject {
    function w(percent) { return 320 * percent / 100 }
    function h(percent) { return 360 * percent / 100 }
    function l(percent) { return 320 * percent / 100 }
}
