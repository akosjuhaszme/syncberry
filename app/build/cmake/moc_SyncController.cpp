/****************************************************************************
** Meta object code from reading C++ file 'SyncController.h'
**
** Created by: The Qt Meta Object Compiler version 63 (Qt 4.8.6)
**
** WARNING! All changes made in this file will be lost!
*****************************************************************************/

#include "../../src/SyncController.h"
#if !defined(Q_MOC_OUTPUT_REVISION)
#error "The header file 'SyncController.h' doesn't include <QObject>."
#elif Q_MOC_OUTPUT_REVISION != 63
#error "This file was generated using the moc from 4.8.6. It"
#error "cannot be used with the include files from this version of Qt."
#error "(The moc has changed too much.)"
#endif

QT_BEGIN_MOC_NAMESPACE
static const uint qt_meta_data_SyncController[] = {

 // content:
       6,       // revision
       0,       // classname
       0,    0, // classinfo
      10,   14, // methods
       4,   64, // properties
       0,    0, // enums/sets
       0,    0, // constructors
       0,       // flags
       3,       // signalCount

 // signals: signature, parameters, type, tag, flags
      16,   15,   15,   15, 0x05,
      31,   15,   15,   15, 0x05,
      45,   15,   15,   15, 0x05,

 // slots: signature, parameters, type, tag, flags
      58,   15,   15,   15, 0x08,
      76,   15,   15,   15, 0x08,
      97,   15,   15,   15, 0x08,

 // methods: signature, parameters, type, tag, flags
     116,  110,   15,   15, 0x02,
     134,   15,   15,   15, 0x02,
     147,   15,   15,   15, 0x02,
     157,   15,   15,   15, 0x02,

 // properties: name, type, flags
     172,  167, 0x01495001,
     181,  167, 0x01495001,
     194,  186, 0x0a495001,
     198,  186, 0x0a495001,

 // properties: notify_signal_id
       0,
       1,
       2,
       1,

       0        // eod
};

static const char qt_meta_stringdata_SyncController[] = {
    "SyncController\0\0tokenChanged()\0"
    "busyChanged()\0logChanged()\0onProjectsReply()\0"
    "onProjectDataReply()\0onAutoSync()\0"
    "token\0setToken(QString)\0clearToken()\0"
    "syncNow()\0copyLog()\0bool\0hasToken\0"
    "busy\0QString\0log\0lastSync\0"
};

void SyncController::qt_static_metacall(QObject *_o, QMetaObject::Call _c, int _id, void **_a)
{
    if (_c == QMetaObject::InvokeMetaMethod) {
        Q_ASSERT(staticMetaObject.cast(_o));
        SyncController *_t = static_cast<SyncController *>(_o);
        switch (_id) {
        case 0: _t->tokenChanged(); break;
        case 1: _t->busyChanged(); break;
        case 2: _t->logChanged(); break;
        case 3: _t->onProjectsReply(); break;
        case 4: _t->onProjectDataReply(); break;
        case 5: _t->onAutoSync(); break;
        case 6: _t->setToken((*reinterpret_cast< const QString(*)>(_a[1]))); break;
        case 7: _t->clearToken(); break;
        case 8: _t->syncNow(); break;
        case 9: _t->copyLog(); break;
        default: ;
        }
    }
}

const QMetaObjectExtraData SyncController::staticMetaObjectExtraData = {
    0,  qt_static_metacall 
};

const QMetaObject SyncController::staticMetaObject = {
    { &QObject::staticMetaObject, qt_meta_stringdata_SyncController,
      qt_meta_data_SyncController, &staticMetaObjectExtraData }
};

#ifdef Q_NO_DATA_RELOCATION
const QMetaObject &SyncController::getStaticMetaObject() { return staticMetaObject; }
#endif //Q_NO_DATA_RELOCATION

const QMetaObject *SyncController::metaObject() const
{
    return QObject::d_ptr->metaObject ? QObject::d_ptr->metaObject : &staticMetaObject;
}

void *SyncController::qt_metacast(const char *_clname)
{
    if (!_clname) return 0;
    if (!strcmp(_clname, qt_meta_stringdata_SyncController))
        return static_cast<void*>(const_cast< SyncController*>(this));
    return QObject::qt_metacast(_clname);
}

int SyncController::qt_metacall(QMetaObject::Call _c, int _id, void **_a)
{
    _id = QObject::qt_metacall(_c, _id, _a);
    if (_id < 0)
        return _id;
    if (_c == QMetaObject::InvokeMetaMethod) {
        if (_id < 10)
            qt_static_metacall(this, _c, _id, _a);
        _id -= 10;
    }
#ifndef QT_NO_PROPERTIES
      else if (_c == QMetaObject::ReadProperty) {
        void *_v = _a[0];
        switch (_id) {
        case 0: *reinterpret_cast< bool*>(_v) = hasToken(); break;
        case 1: *reinterpret_cast< bool*>(_v) = busy(); break;
        case 2: *reinterpret_cast< QString*>(_v) = log(); break;
        case 3: *reinterpret_cast< QString*>(_v) = lastSync(); break;
        }
        _id -= 4;
    } else if (_c == QMetaObject::WriteProperty) {
        _id -= 4;
    } else if (_c == QMetaObject::ResetProperty) {
        _id -= 4;
    } else if (_c == QMetaObject::QueryPropertyDesignable) {
        _id -= 4;
    } else if (_c == QMetaObject::QueryPropertyScriptable) {
        _id -= 4;
    } else if (_c == QMetaObject::QueryPropertyStored) {
        _id -= 4;
    } else if (_c == QMetaObject::QueryPropertyEditable) {
        _id -= 4;
    } else if (_c == QMetaObject::QueryPropertyUser) {
        _id -= 4;
    }
#endif // QT_NO_PROPERTIES
    return _id;
}

// SIGNAL 0
void SyncController::tokenChanged()
{
    QMetaObject::activate(this, &staticMetaObject, 0, 0);
}

// SIGNAL 1
void SyncController::busyChanged()
{
    QMetaObject::activate(this, &staticMetaObject, 1, 0);
}

// SIGNAL 2
void SyncController::logChanged()
{
    QMetaObject::activate(this, &staticMetaObject, 2, 0);
}
QT_END_MOC_NAMESPACE
