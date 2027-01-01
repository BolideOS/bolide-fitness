import QtQuick 2.9
import org.bolide.fitness 1.0

// The shipped page, which CMake copies here under this name, plus the counter.
ShippedWorkoutFolderPage {
    Component.onCompleted: FitnessRuntime.folderPagesBuilt++
}
