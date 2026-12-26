#ifndef CKOBJECTRMANAGER_H
#define CKOBJECTRMANAGER_H

#include "CKDefines.h"
#include "CKBaseManager.h"
#include "CKDependencies.h"
#include "XObjectArray.h"

typedef XHashTable<void *, CK_ID> XObjectAppDataTable;

struct CKDeferredDeletion {
    CKDependencies m_Dependencies;
    CKDependencies *m_DependenciesPtr;
    CKDWORD m_Flags;
};

class DLL_EXPORT CKObjectManager : public CKBaseManager
{
public:
    int ObjectsByClass(CK_CLASSID cid, CKBOOL derived, CK_ID *obj_ids);
    int GetObjectsCount();
    CKObject *GetObject(CK_ID id);
    CKObjectHandle GetObjectHandle(CK_ID id);
    CKObject *GetObjectByHandle(const CKObjectHandle &handle);

    CKERROR DeleteAllObjects();
    CKERROR ClearAllObjects();

    CKBOOL IsObjectSafe(CKObject *iObject);

    CKERROR DeleteObjects(CK_ID *obj_ids, int Count, CK_CLASSID cid, CKDWORD Flags = 0);

    CKERROR GetRootEntities(XObjectPointerArray &array);

    int GetObjectsCountByClassID(CK_CLASSID cid);
    CK_ID *GetObjectsListByClassID(CK_CLASSID cid);
    // The order the objects of exactly this class are listed in. Refuses any
    // list that does not hold the same objects.
    CKERROR SetClassObjectOrder(CK_CLASSID cid, const XObjectArray &ids);

    CK_ID RegisterObject(CKObject *iObject);
    void FinishRegisterObject(CKObject *iObject);
    void UnRegisterObject(CK_ID id);

    // The highest number given out so far and the numbers to give out again,
    // the last one first. A number below count that has no object and is not
    // listed stays unused; one above count is new again.
    // Changes nothing when it refuses: a listed number is in use,
    // listed twice or out of range, or an object has a number above count.
    CKERROR SetFreeObjectIDs(int count, const XObjectArray &ids);

    CKObject *GetObjectByName(CKSTRING name, CKObject *previous = NULL);
    CKObject *GetObjectByName(CKSTRING name, CK_CLASSID cid, CKObject *previous = NULL);
    CKObject *GetObjectByNameAndParentClass(CKSTRING name, CK_CLASSID pcid, CKObject *previous = NULL);
    CKERROR GetObjectListByType(CK_CLASSID cid, XObjectPointerArray &array, CKBOOL derived);

    CKBOOL InLoadSession();
    void StartLoadSession(CKDWORD MaxObjectID);
    void EndLoadSession();

    void RegisterLoadObject(CKObject *iObject, CK_ID ObjectID);

    CK_ID RealId(CK_ID id);

    int CheckIDArray(CK_ID *obj_ids, int Count);
    int CheckIDArrayPredeleted(CK_ID *obj_ids, int Count);

    CKDeferredDeletion *MatchDeletion(CKDependencies *depoptions = NULL, CKDWORD Flags = 0);
    void RegisterDeletion(CKDeferredDeletion *deletion);

    int GetDynamicIDCount();
    CK_ID GetDynamicID(int index);
    // The order dynamic objects are listed and destroyed in. Refuses any list
    // that does not hold the same objects.
    CKERROR SetDynamicObjectOrder(const XObjectArray &ids);

    void DeleteAllDynamicObjects();

    void SetDynamic(CKObject *iObject);
    void UnSetDynamic(CKObject *iObject);

    //-------------------------------------------------------------------------
    // Internal functions

    virtual CKERROR PostProcess();
    virtual CKERROR OnCKReset();
    virtual CKDWORD GetValidFunctionsMask()
    {
        return CKMANAGER_FUNC_PostProcess |
               CKMANAGER_FUNC_OnCKReset;
    }

    virtual ~CKObjectManager();

    CKObjectManager(CKContext *Context);

    CKDWORD GetGroupGlobalIndex();
    void ReleaseGroupGlobalIndex(CKDWORD index);

    int GetSceneGlobalIndex();
    void ReleaseSceneGlobalIndex(int index);

    void *GetObjectAppData(CK_ID id);
    void SetObjectAppData(CK_ID id, void *arg);

    void AddSingleObjectActivity(CKSceneObject *o, CK_ID id);
    int GetSingleObjectActivity(CKSceneObject *o, CK_ID &id);

public:
    int m_ObjectCount;
    XClassArray<XObjectArray> m_ClassLists;
    CK_ID *m_LoadSession;
    int m_AllocatedObjectCount;
    CKBOOL m_NeedDeleteAllDynamicObjects;
    CKBOOL m_InLoadSession;
    CKDWORD m_MaxObjectID;
    XObjectAppDataTable m_ObjectAppData;
    XHashID m_SingleObjectActivities;
    XObjectArray m_FreeObjectIDs;
    XArray<CKDeferredDeletion *> m_DeferredDeletions[4];
    XObjectArray m_DynamicObjects;
    XBitArray m_SceneGlobalIndex;
    XBitArray m_GroupGlobalIndex;

private:
    enum { MaxObjectSlots = 1 << 24 };

    void ReserveObjectSlots(int count);

    struct ObjectSlot {
        CKObject *Object;
        CKQWORD Lifetime;
    };
    ObjectSlot *m_ObjectSlots;
};

#endif // CKOBJECTRMANAGER_H
