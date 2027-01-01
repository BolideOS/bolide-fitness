import QtQuick 2.9
import org.asteroid.controls 1.0

Application {
    id: application

    FitnessView {
        anchors.fill: parent
        // While a section is open its left edge means "back". The shell would
        // otherwise take a swipe that starts there and close the app.
        onNavStateChanged:
            application.setOverridesSystemGestures(navState === "l2")
    }
}
