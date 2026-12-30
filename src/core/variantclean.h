/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Values that D-Bus cannot carry. libdbus aborts the whole process when a map
 * with an empty QVariant is sent, so anything published has them removed.
 */

#ifndef VARIANTCLEAN_H
#define VARIANTCLEAN_H

#include <QVariant>

namespace VariantClean {

inline bool isEmpty(const QVariant &value)
{
    return !value.isValid()
        || value.userType() == QMetaType::Nullptr;
}

/** @p map without empty values, at any depth. */
inline QVariantMap withoutEmpty(const QVariantMap &map);

inline QVariant withoutEmpty(const QVariant &value)
{
    if (value.userType() == QMetaType::QVariantMap)
        return withoutEmpty(value.toMap());
    if (value.userType() == QMetaType::QVariantList) {
        QVariantList list;
        for (const QVariant &item : value.toList()) {
            if (!isEmpty(item))
                list.append(withoutEmpty(item));
        }
        return list;
    }
    return value;
}

inline QVariantMap withoutEmpty(const QVariantMap &map)
{
    QVariantMap result;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        if (!isEmpty(it.value()))
            result.insert(it.key(), withoutEmpty(it.value()));
    }
    return result;
}

} // namespace VariantClean

#endif // VARIANTCLEAN_H
