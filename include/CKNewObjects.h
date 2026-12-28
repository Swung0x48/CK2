#ifndef CKNEWOBJECTS_H
#define CKNEWOBJECTS_H

#include "CKContext.h"

// One cursor per context and exact class. Use with classes registered in
// creation order, such as parameters and behaviors. Restart the cursor after
// restoring a different object table or reordering the class list.
class CKNewObjects {
public:
    explicit CKNewObjects(CK_CLASSID cid) : m_Class(cid), m_Newest(0) {}

    // Visit the new suffix in registration order. The callback must leave
    // the class list intact. Deletion between visits can recycle an ID, but
    // the new occupant always has a new lifetime.
    template<class Function>
    void Each(CKContext *context, Function visit) {
        const int count = context->GetObjectsCountByClassID(m_Class);
        const CK_ID *ids = context->GetObjectsListByClassID(m_Class);
        int first = count;
        CKQWORD newest = m_Newest;
        while (first > 0) {
            const CKQWORD made = context->GetObjectHandle(ids[first - 1]).Lifetime;
            if (made && made <= m_Newest) break;
            if (made > newest) newest = made;
            --first;
        }
        m_Newest = newest;
        for (int i = first; i < count; ++i) {
            if (CKObject *object = context->GetObject(ids[i])) visit(object);
        }
    }

    static CKBOOL IsInOrder(CKContext *context, CK_CLASSID cid) {
        const int count = context->GetObjectsCountByClassID(cid);
        const CK_ID *ids = context->GetObjectsListByClassID(cid);
        CKQWORD previous = 0;
        for (int i = 0; i < count; ++i) {
            const CKQWORD made = context->GetObjectHandle(ids[i]).Lifetime;
            if (!made) continue;
            if (made <= previous) return FALSE;
            previous = made;
        }
        return TRUE;
    }

private:
    CK_CLASSID m_Class;
    CKQWORD m_Newest;
};

#endif // CKNEWOBJECTS_H
