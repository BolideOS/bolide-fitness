import QtQuick 2.9

QtObject {
    property string key: ""
    property var defaultValue
    property var value: configuredValue()

    function configuredValue()
    {
        var propertyName = ""
        if (key === "/org/bolideos/settings/text-size")
            propertyName = "bolideFitnessTestTextSize"
        else if (key === "/org/bolideos/settings/control-size")
            propertyName = "bolideFitnessTestControlSize"
        else if (key === "/org/bolideos/settings/font-family")
            propertyName = "bolideFitnessTestFontFamily"
        if (propertyName.length === 0)
            return defaultValue
        var configured =
            Qt.application.property(propertyName)
        return configured === undefined
                || configured === null
            ? defaultValue
            : configured
    }
}
