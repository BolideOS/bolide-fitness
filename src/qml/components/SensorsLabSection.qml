import QtQuick 2.9
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// Small caption above a group of Sensors Lab rows.
AdaptiveLabel {
    width: parent ? parent.width : 0
    basePixelSize: 14
    font.bold: true
    color: AppColors.accent
    elide: Text.ElideRight
    maximumLineCount: 1
}
