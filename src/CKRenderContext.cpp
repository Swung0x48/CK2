#include "CKRenderContext.h"
#include "CKCamera.h"

CKRenderContext::CKRenderContext(CKContext *Context, CKSTRING name) : CKObject(Context, name) {
	if (!Context->m_BehaviorContext.CurrentRenderContext)
		Context->m_BehaviorContext.CurrentRenderContext = this;
}

CKRenderContext::~CKRenderContext() {
    if (m_Context->m_BehaviorContext.CurrentRenderContext == this)
        m_Context->m_BehaviorContext.CurrentRenderContext = nullptr;
}

VxRect CKRenderContext::Get2dTargetRect(CKBOOL viewport) {
    VxRect rect;
    if (viewport) {
        GetViewRect(rect);
        rect.Translate(-rect.GetTopLeft());
    } else {
        rect = VxRect(0, 0, (float) GetWidth(), (float) GetHeight());
    }
    return rect;
}

VxRect CKRenderContext::Get2dRect(CKBOOL viewport) {
    VxRect rect = Get2dTargetRect(viewport);
    if (!(GetCurrentRenderOptions() & CK_RENDER_FIT2DTOCAMERA))
        return rect;

    int width = 4, height = 3;
    if (CKCamera *camera = GetAttachedCamera())
        camera->GetAspectRatio(width, height);
    if (width <= 0 || height <= 0 || rect.right <= 0 || rect.bottom <= 0)
        return rect;

    const float scale = XMin(rect.right / width, rect.bottom / height);
    rect.SetCenter(rect.GetHCenter(), rect.GetVCenter(), width * scale * .5f, height * scale * .5f);
    return rect;
}
