/* -*- Mode: C; tab-width: 8; indent-tabs-mode: nil; c-basic-offset: 4 -*-
 * vim: set ts=8 sw=4 et tw=78:
 *
 * ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * The contents of this file are subject to the Mozilla Public License Version
 * 1.1 (the "License"); you may not use this file except in compliance with
 * the License. You may obtain a copy of the License at
 * http://www.mozilla.org/MPL/
 *
 * Software distributed under the License is distributed on an "AS IS" basis,
 * WITHOUT WARRANTY OF ANY KIND, either express or implied. See the License
 * for the specific language governing rights and limitations under the
 * License.
 *
 * The Original Code is Mozilla Communicator client code, released
 * March 31, 1998.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/*
 * JavaScript iterators.
 */
#include "jsstddef.h"
#include <string.h>     /* for memcpy */
#include "jstypes.h"
#include "jsutil.h"
#include "jsarena.h"
#include "jsapi.h"
#include "jsarray.h"
#include "jsatom.h"
#include "jsbool.h"
#include "jscntxt.h"
#include "jsconfig.h"
#include "jsexn.h"
#include "jsfun.h"
#include "jsgc.h"
#include "jsinterp.h"
#include "jsiter.h"
#include "jsparse.h"
#include "jslock.h"
#include "jsnum.h"
#include "jsobj.h"
#include "jsopcode.h"
#include "jsscope.h"
#include "jsscript.h"
#include "jsstr.h"

#if JS_HAS_XML_SUPPORT
#include "jsxml.h"
#endif

extern const char js_throw_str[]; /* from jsscan.h */

#define JSSLOT_ITER_STATE       (JSSLOT_PRIVATE)
#define JSSLOT_ITER_FLAGS       (JSSLOT_PRIVATE + 1)

#if JSSLOT_ITER_FLAGS >= JS_INITIAL_NSLOTS
#error JS_INITIAL_NSLOTS must be greater than JSSLOT_ITER_FLAGS.
#endif

/*
 * Shared code to close iterator's state either through an explicit call or
 * when GC detects that the iterator is no longer reachable.
 */
void
js_CloseIteratorState(JSContext *cx, JSObject *iterobj)
{
    jsval *slots;
    jsval state, parent;
    JSObject *iterable;

    JS_ASSERT(JS_InstanceOf(cx, iterobj, &js_IteratorClass, NULL));
    slots = iterobj->slots;

    /* Avoid double work if js_CloseNativeIterator was called on obj. */
    state = slots[JSSLOT_ITER_STATE];
    if (JSVAL_IS_NULL(state))
        return;

    /* Protect against failure to fully initialize obj. */
    parent = slots[JSSLOT_PARENT];
    if (!JSVAL_IS_PRIMITIVE(parent)) {
        iterable = JSVAL_TO_OBJECT(parent);
#if JS_HAS_XML_SUPPORT
        if ((JSVAL_TO_INT(slots[JSSLOT_ITER_FLAGS]) & JSITER_FOREACH) &&
            OBJECT_IS_XML(cx, iterable)) {
            ((JSXMLObjectOps *) iterable->map->ops)->
                enumerateValues(cx, iterable, JSENUMERATE_DESTROY, &state,
                                NULL, NULL);
        } else
#endif
            OBJ_ENUMERATE(cx, iterable, JSENUMERATE_DESTROY, &state, NULL);
    }
    slots[JSSLOT_ITER_STATE] = JSVAL_NULL;
}

JSClass js_IteratorClass = {
    "Iterator",
    JSCLASS_HAS_RESERVED_SLOTS(2) | /* slots for state and flags */
    JSCLASS_HAS_CACHED_PROTO(JSProto_Iterator),
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   JS_FinalizeStub,
    JSCLASS_NO_OPTIONAL_MEMBERS
};

static JSBool
InitNativeIterator(JSContext *cx, JSObject *iterobj, JSObject *obj, uintN flags)
{
    jsval state;
    JSBool ok;

    JS_ASSERT(JSVAL_TO_PRIVATE(iterobj->slots[JSSLOT_CLASS]) ==
              &js_IteratorClass);

    /* Initialize iterobj in case of enumerate hook failure. */
    iterobj->slots[JSSLOT_PARENT] = OBJECT_TO_JSVAL(obj);
    iterobj->slots[JSSLOT_ITER_STATE] = JSVAL_NULL;
    iterobj->slots[JSSLOT_ITER_FLAGS] = INT_TO_JSVAL(flags);
    if (!js_RegisterCloseableIterator(cx, iterobj))
        return JS_FALSE;
    if (!obj)
        return JS_TRUE;

    ok =
#if JS_HAS_XML_SUPPORT
         ((flags & JSITER_FOREACH) && OBJECT_IS_XML(cx, obj))
         ? ((JSXMLObjectOps *) obj->map->ops)->
               enumerateValues(cx, obj, JSENUMERATE_INIT, &state, NULL, NULL)
         :
#endif
           OBJ_ENUMERATE(cx, obj, JSENUMERATE_INIT, &state, NULL);
    if (!ok)
        return JS_FALSE;

    iterobj->slots[JSSLOT_ITER_STATE] = state;
    if (flags & JSITER_ENUMERATE) {
        /*
         * The enumerating iterator needs the original object to suppress
         * enumeration of deleted or shadowed prototype properties. Since the
         * enumerator never escapes to scripts, we use the prototype slot to
         * store the original object.
         */
        JS_ASSERT(obj != iterobj);
        iterobj->slots[JSSLOT_PROTO] = OBJECT_TO_JSVAL(obj);
    }
    return JS_TRUE;
}

static JSBool
Iterator(JSContext *cx, JSObject *iterobj, uintN argc, jsval *argv, jsval *rval)
{
    JSBool keyonly;
    uintN flags;
    JSObject *obj;

    keyonly = JS_FALSE;
    if (!js_ValueToBoolean(cx, argv[1], &keyonly))
        return JS_FALSE;
    flags = keyonly ? 0 : JSITER_FOREACH;

    if (cx->fp->flags & JSFRAME_CONSTRUCTING) {
        /* XXX work around old valueOf call hidden beneath js_ValueToObject */
        if (!JSVAL_IS_PRIMITIVE(argv[0])) {
            obj = JSVAL_TO_OBJECT(argv[0]);
        } else {
            obj = js_ValueToNonNullObject(cx, argv[0]);
            if (!obj)
                return JS_FALSE;
            argv[0] = OBJECT_TO_JSVAL(obj);
        }
        return InitNativeIterator(cx, iterobj, obj, flags);
    }

    *rval = argv[0];
    return js_ValueToIterator(cx, flags, rval);
}

static JSBool
NewKeyValuePair(JSContext *cx, jsid key, jsval val, jsval *rval)
{
    jsval vec[2];
    JSTempValueRooter tvr;
    JSObject *aobj;

    vec[0] = ID_TO_VALUE(key);
    vec[1] = val;

    JS_PUSH_TEMP_ROOT(cx, 2, vec, &tvr);
    aobj = js_NewArrayObject(cx, 2, vec);
    *rval = OBJECT_TO_JSVAL(aobj);
    JS_POP_TEMP_ROOT(cx, &tvr);

    return aobj != NULL;
}

static JSBool
IteratorNextImpl(JSContext *cx, JSObject *obj, jsval *rval)
{
    JSObject *iterable;
    jsval state;
    uintN flags;
    JSBool foreach, ok;
    jsid id;

    JS_ASSERT(OBJ_GET_CLASS(cx, obj) == &js_IteratorClass);

    iterable = OBJ_GET_PARENT(cx, obj);
    JS_ASSERT(iterable);
    state = OBJ_GET_SLOT(cx, obj, JSSLOT_ITER_STATE);
    if (JSVAL_IS_NULL(state))
        goto stop;

    flags = JSVAL_TO_INT(OBJ_GET_SLOT(cx, obj, JSSLOT_ITER_FLAGS));
    JS_ASSERT(!(flags & JSITER_ENUMERATE));
    foreach = (flags & JSITER_FOREACH) != 0;
    ok =
#if JS_HAS_XML_SUPPORT
         (foreach && OBJECT_IS_XML(cx, iterable))
         ? ((JSXMLObjectOps *) iterable->map->ops)->
               enumerateValues(cx, iterable, JSENUMERATE_NEXT, &state,
                               &id, rval)
         :
#endif
           OBJ_ENUMERATE(cx, iterable, JSENUMERATE_NEXT, &state, &id);
    if (!ok)
        return JS_FALSE;

    OBJ_SET_SLOT(cx, obj, JSSLOT_ITER_STATE, state);
    if (JSVAL_IS_NULL(state))
        goto stop;

    if (foreach) {
#if JS_HAS_XML_SUPPORT
        if (!OBJECT_IS_XML(cx, iterable) &&
            !OBJ_GET_PROPERTY(cx, iterable, id, rval)) {
            return JS_FALSE;
        }
#endif
        if (!NewKeyValuePair(cx, id, *rval, rval))
            return JS_FALSE;
    } else {
        *rval = ID_TO_VALUE(id);
    }
    return JS_TRUE;

  stop:
    JS_ASSERT(OBJ_GET_SLOT(cx, obj, JSSLOT_ITER_STATE) == JSVAL_NULL);
    *rval = JSVAL_HOLE;
    return JS_TRUE;
}

static JSBool
js_ThrowStopIteration(JSContext *cx, JSObject *obj)
{
    jsval v;

    JS_ASSERT(!JS_IsExceptionPending(cx));
    if (js_FindClassObject(cx, NULL, INT_TO_JSID(JSProto_StopIteration), &v))
        JS_SetPendingException(cx, v);
    return JS_FALSE;
}

static JSBool
iterator_next(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
              jsval *rval)
{
    if (!JS_InstanceOf(cx, obj, &js_IteratorClass, argv))
        return JS_FALSE;

    if (!IteratorNextImpl(cx, obj, rval))
        return JS_FALSE;

    if (*rval == JSVAL_HOLE) {
        *rval = JSVAL_NULL;
        js_ThrowStopIteration(cx, obj);
        return JS_FALSE;
    }
    return JS_TRUE;
}

static JSBool
iterator_self(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
              jsval *rval)
{
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

static JSFunctionSpec iterator_methods[] = {
    {js_iterator_str, iterator_self, 0,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {js_next_str,     iterator_next, 0,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {0,0,0,0,0}
};

uintN
js_GetNativeIteratorFlags(JSContext *cx, JSObject *iterobj)
{
    if (OBJ_GET_CLASS(cx, iterobj) != &js_IteratorClass)
        return 0;
    return JSVAL_TO_INT(OBJ_GET_SLOT(cx, iterobj, JSSLOT_ITER_FLAGS));
}

void
js_CloseNativeIterator(JSContext *cx, JSObject *iterobj)
{
    uintN flags;

    /*
     * If this iterator is not an instance of the native default iterator
     * class, leave it to be GC'ed.
     */
    if (!JS_InstanceOf(cx, iterobj, &js_IteratorClass, NULL))
        return;

    /*
     * If this iterator was not created by js_ValueToIterator called from the
     * for-in loop code in js_Interpret, leave it to be GC'ed.
     */
    flags = JSVAL_TO_INT(OBJ_GET_SLOT(cx, iterobj, JSSLOT_ITER_FLAGS));
    if (!(flags & JSITER_ENUMERATE))
        return;

    js_CloseIteratorState(cx, iterobj);
}

/*
 * for-of.  The loop gets a native iterator object that never escapes to
 * scripts: its parent slot holds either an array-like object that is read by
 * index, or an object with a next() method (FOROF_PROTOCOL).  The index is
 * kept above the flag bits; the state slot stays null, so that closing the
 * iterator does nothing.
 */
#define FOROF_PROTOCOL  0x10
#define FOROF_SHIFT     5
#define FOROF_LIMIT     ((jsuint) 1 << 24)

static JSBool
ReportNotIterable(JSContext *cx)
{
    JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL, JSMSG_NOT_ITERABLE);
    return JS_FALSE;
}

/* Find obj[Symbol.iterator], where Symbol is the one of the script's global. */
static JSBool
GetSymbolIterator(JSContext *cx, JSObject *obj, jsval *fvalp)
{
    JSObject *global, *parent;
    jsval v;
    JSString *str;
    JSAtom *atom;

    *fvalp = JSVAL_VOID;
    global = (cx->fp && cx->fp->scopeChain)
             ? cx->fp->scopeChain
             : cx->globalObject;
    if (!global)
        return JS_TRUE;
    while ((parent = OBJ_GET_PARENT(cx, global)) != NULL)
        global = parent;
    if (!JS_GetProperty(cx, global, "Symbol", &v))
        return JS_FALSE;
    if (JSVAL_IS_PRIMITIVE(v))
        return JS_TRUE;
    if (!JS_GetProperty(cx, JSVAL_TO_OBJECT(v), "iterator", &v))
        return JS_FALSE;
    if (JSVAL_IS_VOID(v))
        return JS_TRUE;
    str = js_ValueToString(cx, v);
    if (!str)
        return JS_FALSE;
    atom = js_AtomizeString(cx, str, 0);
    if (!atom)
        return JS_FALSE;
    return OBJ_GET_PROPERTY(cx, obj, ATOM_TO_JSID(atom), fvalp);
}

static JSBool
InitForOfIterator(JSContext *cx, jsval *vp)
{
    JSObject *obj, *iterobj;
    JSClass *clasp;
    JSTempValueRooter tvr;
    jsval fval, v;
    uintN flags;
    JSBool ok;

    if (JSVAL_IS_NULL(*vp) || JSVAL_IS_VOID(*vp))
        return ReportNotIterable(cx);
    if (!js_ValueToObject(cx, *vp, &obj) || !obj)
        return JS_FALSE;

    flags = JSITER_FOROF;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, obj, &tvr);
    ok = JS_FALSE;
    clasp = OBJ_GET_CLASS(cx, obj);
    if (clasp != &js_ArrayClass && clasp != &js_StringClass &&
        clasp != &js_ArgumentsClass) {
        if (!GetSymbolIterator(cx, obj, &fval))
            goto out;
        if (JS_TypeOfValue(cx, fval) == JSTYPE_FUNCTION) {
            if (!js_InternalCall(cx, obj, fval, 0, NULL, &v))
                goto out;
            if (JSVAL_IS_PRIMITIVE(v)) {
                ReportNotIterable(cx);
                goto out;
            }
            obj = JSVAL_TO_OBJECT(v);
            tvr.u.value = v;
            flags |= FOROF_PROTOCOL;
        } else {
            if (!JS_GetProperty(cx, obj, "length", &v))
                goto out;
            if (!JSVAL_IS_NUMBER(v)) {
                if (!JS_GetProperty(cx, obj, "next", &v))
                    goto out;
                if (JS_TypeOfValue(cx, v) != JSTYPE_FUNCTION) {
                    ReportNotIterable(cx);
                    goto out;
                }
                flags |= FOROF_PROTOCOL;
            }
        }
    }

    iterobj = js_NewObject(cx, &js_IteratorClass, NULL, NULL);
    if (!iterobj)
        goto out;
    iterobj->slots[JSSLOT_PARENT] = OBJECT_TO_JSVAL(obj);
    iterobj->slots[JSSLOT_ITER_STATE] = JSVAL_NULL;
    iterobj->slots[JSSLOT_ITER_FLAGS] = INT_TO_JSVAL(flags);
    *vp = OBJECT_TO_JSVAL(iterobj);
    ok = JS_TRUE;

  out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
CallForOfNext(JSContext *cx, JSObject *iterobj, uintN flags, jsval *rval)
{
    JSObject *obj;
    JSTempValueRooter tvr;
    jsval v, done;
    JSString *str;
    const jschar *chars;
    jsuint index, length, n;
    JSBool ok, isDone;

    obj = JSVAL_TO_OBJECT(iterobj->slots[JSSLOT_PARENT]);
    if (flags & FOROF_PROTOCOL) {
        if (!JS_GetProperty(cx, obj, "next", &v) ||
            !js_InternalCall(cx, obj, v, 0, NULL, &v)) {
            return JS_FALSE;
        }
        if (JSVAL_IS_PRIMITIVE(v))
            return ReportNotIterable(cx);
        JS_PUSH_SINGLE_TEMP_ROOT(cx, v, &tvr);
        ok = JS_GetProperty(cx, JSVAL_TO_OBJECT(v), "done", &done) &&
             js_ValueToBoolean(cx, done, &isDone);
        if (ok) {
            if (isDone)
                *rval = JSVAL_HOLE;
            else
                ok = JS_GetProperty(cx, JSVAL_TO_OBJECT(v), "value", rval);
        }
        JS_POP_TEMP_ROOT(cx, &tvr);
        return ok;
    }

    index = (jsuint) JSVAL_TO_INT(iterobj->slots[JSSLOT_ITER_FLAGS])
            >> FOROF_SHIFT;
    *rval = JSVAL_HOLE;
    if (index >= FOROF_LIMIT)
        return JS_TRUE;
    n = 1;
    if (OBJ_GET_CLASS(cx, obj) == &js_StringClass) {
        str = js_ValueToString(cx, OBJECT_TO_JSVAL(obj));
        if (!str)
            return JS_FALSE;
        length = JSSTRING_LENGTH(str);
        if (index >= length)
            return JS_TRUE;
        /* One code point: keep a surrogate pair together. */
        chars = JSSTRING_CHARS(str);
        if (chars[index] >= 0xD800 && chars[index] <= 0xDBFF &&
            index + 1 < length &&
            chars[index + 1] >= 0xDC00 && chars[index + 1] <= 0xDFFF) {
            n = 2;
        }
        str = js_NewStringCopyN(cx, chars + index, n, 0);
        if (!str)
            return JS_FALSE;
        *rval = STRING_TO_JSVAL(str);
    } else {
        if (!js_GetLengthProperty(cx, obj, &length))
            return JS_FALSE;
        if (index >= length)
            return JS_TRUE;
        if (!OBJ_GET_PROPERTY(cx, obj, INT_TO_JSID((jsint) index), rval))
            return JS_FALSE;
    }
    iterobj->slots[JSSLOT_ITER_FLAGS] =
        INT_TO_JSVAL(flags | ((index + n) << FOROF_SHIFT));
    return JS_TRUE;
}

/*
 * Call ToObject(v).__iterator__(keyonly) if ToObject(v).__iterator__ exists.
 * Otherwise construct the defualt iterator.
 */
JSBool
js_ValueToIterator(JSContext *cx, uintN flags, jsval *vp)
{
    JSObject *obj;
    JSTempValueRooter tvr;
    const JSAtom *atom;
    JSBool ok;
    JSObject *iterobj;
    jsval arg;
    JSString *str;

    if (flags & JSITER_FOROF)
        return InitForOfIterator(cx, vp);

    JS_ASSERT(!(flags & ~(JSITER_ENUMERATE |
                          JSITER_FOREACH |
                          JSITER_KEYVALUE)));

    /* JSITER_KEYVALUE must always come with JSITER_FOREACH */
    JS_ASSERT(!(flags & JSITER_KEYVALUE) || (flags & JSITER_FOREACH));

    /* XXX work around old valueOf call hidden beneath js_ValueToObject */
    if (!JSVAL_IS_PRIMITIVE(*vp)) {
        obj = JSVAL_TO_OBJECT(*vp);
    } else {
        /*
         * Enumerating over null and undefined gives an empty enumerator.
         * This is contrary to ECMA-262 9.9 ToObject, invoked from step 3 of
         * the first production in 12.6.4 and step 4 of the second production,
         * but it's "web JS" compatible.
         */
        if ((flags & JSITER_ENUMERATE)) {
            if (!js_ValueToObject(cx, *vp, &obj))
                return JS_FALSE;
            if (!obj)
                goto default_iter;
        } else {
            obj = js_ValueToNonNullObject(cx, *vp);
            if (!obj)
                return JS_FALSE;
        }
    }

    JS_ASSERT(obj);
    JS_PUSH_TEMP_ROOT_OBJECT(cx, obj, &tvr);

    atom = cx->runtime->atomState.iteratorAtom;
#if JS_HAS_XML_SUPPORT
    if (OBJECT_IS_XML(cx, obj)) {
        if (!js_GetXMLFunction(cx, obj, ATOM_TO_JSID(atom), vp))
            goto bad;
    } else
#endif
    {
        if (!OBJ_GET_PROPERTY(cx, obj, ATOM_TO_JSID(atom), vp))
            goto bad;
    }

    if (JSVAL_IS_VOID(*vp)) {
      default_iter:
        /*
         * Fail over to the default enumerating native iterator.
         *
         * Create iterobj with a NULL parent to ensure that we use the correct
         * scope chain to lookup the iterator's constructor. Since we use the
         * parent slot to keep track of the iterable, we must fix it up after.
         */
        iterobj = js_NewObject(cx, &js_IteratorClass, NULL, NULL);
        if (!iterobj)
            goto bad;

        /* Store iterobj in *vp to protect it from GC (callers must root vp). */
        *vp = OBJECT_TO_JSVAL(iterobj);

        if (!InitNativeIterator(cx, iterobj, obj, flags))
            goto bad;
    } else {
        arg = BOOLEAN_TO_JSVAL((flags & JSITER_FOREACH) == 0);
        if (!js_InternalInvoke(cx, obj, *vp, JSINVOKE_ITERATOR, 1, &arg, vp))
            goto bad;
        if (JSVAL_IS_PRIMITIVE(*vp)) {
            str = js_DecompileValueGenerator(cx, JSDVG_SEARCH_STACK, *vp, NULL);
            if (str) {
                JS_ReportErrorNumberUC(cx, js_GetErrorMessage, NULL,
                                       JSMSG_BAD_ITERATOR_RETURN,
                                       JSSTRING_CHARS(str),
                                       JSSTRING_CHARS(ATOM_TO_STRING(atom)));
            }
            goto bad;
        }
    }

    ok = JS_TRUE;
  out:
    if (obj)
        JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
  bad:
    ok = JS_FALSE;
    goto out;
}

static JSBool
CallEnumeratorNext(JSContext *cx, JSObject *iterobj, uintN flags, jsval *rval)
{
    JSObject *obj, *origobj;
    jsval state;
    JSBool foreach;
    jsid id;
    JSObject *obj2;
    JSBool cond;
    JSClass *clasp;
    JSExtendedClass *xclasp;
    JSProperty *prop;
    JSString *str;

    JS_ASSERT(flags & JSITER_ENUMERATE);
    JS_ASSERT(JSVAL_TO_PRIVATE(iterobj->slots[JSSLOT_CLASS]) ==
              &js_IteratorClass);

    obj = JSVAL_TO_OBJECT(iterobj->slots[JSSLOT_PARENT]);
    origobj = JSVAL_TO_OBJECT(iterobj->slots[JSSLOT_PROTO]);
    state = iterobj->slots[JSSLOT_ITER_STATE];
    if (JSVAL_IS_NULL(state))
        goto stop;

    foreach = (flags & JSITER_FOREACH) != 0;
#if JS_HAS_XML_SUPPORT
    /*
     * Treat an XML object specially only when it starts the prototype chain.
     * Otherwise we need to do the usual deleted and shadowed property checks.
     */
    if (obj == origobj && OBJECT_IS_XML(cx, obj)) {
        if (foreach) {
            JSXMLObjectOps *xmlops = (JSXMLObjectOps *) obj->map->ops;

            if (!xmlops->enumerateValues(cx, obj, JSENUMERATE_NEXT, &state,
                                         &id, rval)) {
                return JS_FALSE;
            }
        } else {
            if (!OBJ_ENUMERATE(cx, obj, JSENUMERATE_NEXT, &state, &id))
                return JS_FALSE;
        }
        iterobj->slots[JSSLOT_ITER_STATE] = state;
        if (JSVAL_IS_NULL(state))
            goto stop;
    } else
#endif
    {
      restart:
        if (!OBJ_ENUMERATE(cx, obj, JSENUMERATE_NEXT, &state, &id))
            return JS_TRUE;

        iterobj->slots[JSSLOT_ITER_STATE] = state;
        if (JSVAL_IS_NULL(state)) {
#if JS_HAS_XML_SUPPORT
            if (OBJECT_IS_XML(cx, obj)) {
                /*
                 * We just finished enumerating an XML obj that is present on
                 * the prototype chain of a non-XML origobj. Stop further
                 * prototype chain searches because XML objects don't
                 * enumerate prototypes.
                 */
                JS_ASSERT(origobj != obj);
                JS_ASSERT(!OBJECT_IS_XML(cx, origobj));
            } else
#endif
            {
                obj = OBJ_GET_PROTO(cx, obj);
                if (obj) {
                    iterobj->slots[JSSLOT_PARENT] = OBJECT_TO_JSVAL(obj);
                    if (!OBJ_ENUMERATE(cx, obj, JSENUMERATE_INIT, &state, NULL))
                        return JS_FALSE;
                    iterobj->slots[JSSLOT_ITER_STATE] = state;
                    if (!JSVAL_IS_NULL(state))
                        goto restart;
                }
            }
            goto stop;
        }

        /* Skip properties not in obj when looking from origobj. */
        if (!OBJ_LOOKUP_PROPERTY(cx, origobj, id, &obj2, &prop))
            return JS_FALSE;
        if (!prop)
            goto restart;
        OBJ_DROP_PROPERTY(cx, obj2, prop);

        /*
         * If the id was found in a prototype object or an unrelated object
         * (specifically, not in an inner object for obj), skip it. This step
         * means that all OBJ_LOOKUP_PROPERTY implementations must return an
         * object further along on the prototype chain, or else possibly an
         * object returned by the JSExtendedClass.outerObject optional hook.
         */
        if (obj != obj2) {
            cond = JS_FALSE;
            clasp = OBJ_GET_CLASS(cx, obj2);
            if (clasp->flags & JSCLASS_IS_EXTENDED) {
                xclasp = (JSExtendedClass *) clasp;
                cond = xclasp->outerObject &&
                    xclasp->outerObject(cx, obj2) == obj;
            }
            if (!cond)
                goto restart;
        }

        if (foreach) {
            /* Get property querying the original object. */
            if (!OBJ_GET_PROPERTY(cx, origobj, id, rval))
                return JS_FALSE;
        }
    }

    if (foreach) {
        if (flags & JSITER_KEYVALUE) {
            if (!NewKeyValuePair(cx, id, *rval, rval))
                return JS_FALSE;
        }
    } else {
        /* Make rval a string for uniformity and compatibility. */
        if (JSID_IS_ATOM(id)) {
            *rval = ATOM_KEY(JSID_TO_ATOM(id));
        }
#if JS_HAS_XML_SUPPORT
        else if (JSID_IS_OBJECT(id)) {
            str = js_ValueToString(cx, OBJECT_JSID_TO_JSVAL(id));
            if (!str)
                return JS_FALSE;
            *rval = STRING_TO_JSVAL(str);
        }
#endif
        else {
            str = js_NumberToString(cx, (jsdouble)JSID_TO_INT(id));
            if (!str)
                return JS_FALSE;
            *rval = STRING_TO_JSVAL(str);
        }
    }
    return JS_TRUE;

  stop:
    JS_ASSERT(iterobj->slots[JSSLOT_ITER_STATE] == JSVAL_NULL);
    *rval = JSVAL_HOLE;
    return JS_TRUE;
}

JSBool
js_CallIteratorNext(JSContext *cx, JSObject *iterobj, jsval *rval)
{
    uintN flags;

    /* Fast path for native iterators */
    if (OBJ_GET_CLASS(cx, iterobj) == &js_IteratorClass) {
        flags = JSVAL_TO_INT(OBJ_GET_SLOT(cx, iterobj, JSSLOT_ITER_FLAGS));
        if (flags & JSITER_FOROF)
            return CallForOfNext(cx, iterobj, flags & ((1 << FOROF_SHIFT) - 1),
                                 rval);
        if (flags & JSITER_ENUMERATE)
            return CallEnumeratorNext(cx, iterobj, flags, rval);

        /*
         * Call next directly as all the methods of the native iterator are
         * read-only and permanent.
         */
        if (!IteratorNextImpl(cx, iterobj, rval))
            return JS_FALSE;
    } else {
        jsid id = ATOM_TO_JSID(cx->runtime->atomState.nextAtom);

        if (!JS_GetMethodById(cx, iterobj, id, &iterobj, rval))
            return JS_FALSE;
        if (!js_InternalCall(cx, iterobj, *rval, 0, NULL, rval)) {
            /* Check for StopIteration. */
            if (!cx->throwing ||
                JSVAL_IS_PRIMITIVE(cx->exception) ||
                OBJ_GET_CLASS(cx, JSVAL_TO_OBJECT(cx->exception))
                    != &js_StopIterationClass) {
                return JS_FALSE;
            }

            /* Inline JS_ClearPendingException(cx). */
            cx->throwing = JS_FALSE;
            cx->exception = JSVAL_VOID;
            *rval = JSVAL_HOLE;
            return JS_TRUE;
        }
    }

    return JS_TRUE;
}

static JSBool
stopiter_hasInstance(JSContext *cx, JSObject *obj, jsval v, JSBool *bp)
{
    *bp = !JSVAL_IS_PRIMITIVE(v) &&
          OBJ_GET_CLASS(cx, JSVAL_TO_OBJECT(v)) == &js_StopIterationClass;
    return JS_TRUE;
}

JSClass js_StopIterationClass = {
    js_StopIteration_str,
    JSCLASS_HAS_CACHED_PROTO(JSProto_StopIteration),
    JS_PropertyStub,  JS_PropertyStub,
    JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,
    JS_ConvertStub,   JS_FinalizeStub,
    NULL,             NULL,
    NULL,             NULL,
    NULL,             stopiter_hasInstance,
    NULL,             NULL
};

#if JS_HAS_GENERATORS

static void
generator_finalize(JSContext *cx, JSObject *obj)
{
    JSGenerator *gen;

    gen = (JSGenerator *) JS_GetPrivate(cx, obj);
    if (gen) {
        /*
         * gen can be open on shutdown when close hooks are ignored or when
         * the embedding cancels scheduled close hooks.
         */
        JS_ASSERT(gen->state == JSGEN_NEWBORN || gen->state == JSGEN_CLOSED ||
                  gen->state == JSGEN_OPEN);
        JS_free(cx, gen);
    }
}

static uint32
generator_mark(JSContext *cx, JSObject *obj, void *arg)
{
    JSGenerator *gen;

    gen = (JSGenerator *) JS_GetPrivate(cx, obj);
    if (gen) {
        /*
         * We must mark argv[-2], as js_MarkStackFrame will not.  Note that
         * js_MarkStackFrame will mark thisp (argv[-1]) and actual arguments,
         * plus any missing formals and local GC roots.
         */
        JS_ASSERT(!JSVAL_IS_PRIMITIVE(gen->frame.argv[-2]));
        GC_MARK(cx, JSVAL_TO_GCTHING(gen->frame.argv[-2]), "generator");
        js_MarkStackFrame(cx, &gen->frame);
    }
    return 0;
}

JSClass js_GeneratorClass = {
    js_Generator_str,
    JSCLASS_HAS_PRIVATE | JSCLASS_IS_ANONYMOUS |
    JSCLASS_HAS_CACHED_PROTO(JSProto_Generator),
    JS_PropertyStub,  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,  JS_ConvertStub,  generator_finalize,
    NULL,             NULL,            NULL,            NULL,
    NULL,             NULL,            generator_mark,  NULL
};

/*
 * Called from the JSOP_GENERATOR case in the interpreter, with fp referring
 * to the frame by which the generator function was activated.  Create a new
 * JSGenerator object, which contains its own JSStackFrame that we populate
 * from *fp.  We know that upon return, the JSOP_GENERATOR opcode will return
 * from the activation in fp, so we can steal away fp->callobj and fp->argsobj
 * if they are non-null.
 */
JSObject *
js_NewGenerator(JSContext *cx, JSStackFrame *fp)
{
    JSObject *obj;
    uintN argc, nargs, nvars, depth, nslots;
    JSGenerator *gen;
    jsval *newsp;

    /* After the following return, failing control flow must goto bad. */
    obj = js_NewObject(cx, &js_GeneratorClass, NULL, NULL);
    if (!obj)
        return NULL;

    /* Load and compute stack slot counts. */
    argc = fp->argc;
    nargs = JS_MAX(argc, fp->fun->nargs);
    nvars = fp->nvars;
    depth = fp->script->depth;
    nslots = 2 + nargs + nvars + 2 * depth;

    /* Allocate obj's private data struct. */
    gen = (JSGenerator *)
          JS_malloc(cx, sizeof(JSGenerator) + (nslots - 1) * sizeof(jsval));
    if (!gen)
        goto bad;

    gen->obj = obj;

    /* Steal away objects reflecting fp and point them at gen->frame. */
    gen->frame.callobj = fp->callobj;
    if (fp->callobj) {
        JS_SetPrivate(cx, fp->callobj, &gen->frame);
        fp->callobj = NULL;
    }
    gen->frame.argsobj = fp->argsobj;
    if (fp->argsobj) {
        JS_SetPrivate(cx, fp->argsobj, &gen->frame);
        fp->argsobj = NULL;
    }

    /* These two references can be shared with fp until it goes away. */
    gen->frame.varobj = fp->varobj;
    gen->frame.thisp = fp->thisp;

    /* Copy call-invariant script and function references. */
    gen->frame.script = fp->script;
    gen->frame.callee = fp->callee;
    gen->frame.fun = fp->fun;

    /* Use newsp to carve space out of gen->stack. */
    newsp = gen->stack;
    gen->arena.next = NULL;
    gen->arena.base = (jsuword) newsp;
    gen->arena.limit = gen->arena.avail = (jsuword) (newsp + nslots);

#define COPY_STACK_ARRAY(vec,cnt,num)                                         \
    JS_BEGIN_MACRO                                                            \
        gen->frame.cnt = cnt;                                                 \
        gen->frame.vec = newsp;                                               \
        newsp += (num);                                                       \
        memcpy(gen->frame.vec, fp->vec, (num) * sizeof(jsval));               \
    JS_END_MACRO

    /* Copy argv, rval, and vars. */
    *newsp++ = fp->argv[-2];
    *newsp++ = fp->argv[-1];
    COPY_STACK_ARRAY(argv, argc, nargs);
    gen->frame.rval = fp->rval;
    COPY_STACK_ARRAY(vars, nvars, nvars);

#undef COPY_STACK_ARRAY

    /* Initialize or copy virtual machine state. */
    gen->frame.down = NULL;
    gen->frame.annotation = NULL;
    gen->frame.scopeChain = fp->scopeChain;
    gen->frame.pc = fp->pc;

    /* Allocate generating pc and operand stack space. */
    gen->frame.spbase = gen->frame.sp = newsp + depth;

    /* Copy remaining state (XXX sharp* and xml* should be local vars). */
    gen->frame.sharpDepth = 0;
    gen->frame.sharpArray = NULL;
    gen->frame.flags = fp->flags | JSFRAME_GENERATOR;
    gen->frame.dormantNext = NULL;
    gen->frame.xmlNamespace = NULL;
    gen->frame.blockChain = NULL;

    /* Note that gen is newborn. */
    gen->state = JSGEN_NEWBORN;

    if (!JS_SetPrivate(cx, obj, gen)) {
        JS_free(cx, gen);
        goto bad;
    }

    /*
     * Register with GC to ensure that suspended finally blocks will be
     * executed.
     */
    js_RegisterGenerator(cx, gen);
    return obj;

  bad:
    cx->weakRoots.newborn[GCX_OBJECT] = NULL;
    return NULL;
}

typedef enum JSGeneratorOp {
    JSGENOP_NEXT,
    JSGENOP_SEND,
    JSGENOP_THROW,
    JSGENOP_CLOSE
} JSGeneratorOp;

/*
 * Start newborn or restart yielding generator and perform the requested
 * operation inside its frame.
 */
static JSBool
SendToGenerator(JSContext *cx, JSGeneratorOp op, JSObject *obj,
                JSGenerator *gen, jsval arg, jsval *rval)
{
    JSStackFrame *fp;
    jsval junk;
    JSArena *arena;
    JSBool ok;

    JS_ASSERT(gen->state ==  JSGEN_NEWBORN || gen->state == JSGEN_OPEN);
    switch (op) {
      case JSGENOP_NEXT:
      case JSGENOP_SEND:
        if (gen->state == JSGEN_OPEN) {
            /*
             * Store the argument to send as the result of the yield
             * expression.
             */
            gen->frame.sp[-1] = arg;
        }
        gen->state = JSGEN_RUNNING;
        break;

      case JSGENOP_THROW:
        JS_SetPendingException(cx, arg);
        gen->state = JSGEN_RUNNING;
        break;

      default:
        JS_ASSERT(op == JSGENOP_CLOSE);
        JS_SetPendingException(cx, JSVAL_ARETURN);
        gen->state = JSGEN_CLOSING;
        break;
    }

    /* Extend the current stack pool with gen->arena. */
    arena = cx->stackPool.current;
    JS_ASSERT(!arena->next);
    JS_ASSERT(!gen->arena.next);
    JS_ASSERT(cx->stackPool.current != &gen->arena);
    cx->stackPool.current = arena->next = &gen->arena;

    /* Push gen->frame around the interpreter activation. */
    fp = cx->fp;
    cx->fp = &gen->frame;
    gen->frame.down = fp;
    ok = js_Interpret(cx, gen->frame.pc, &junk);
    cx->fp = fp;
    gen->frame.down = NULL;

    /* Retract the stack pool and sanitize gen->arena. */
    JS_ASSERT(!gen->arena.next);
    JS_ASSERT(arena->next == &gen->arena);
    JS_ASSERT(cx->stackPool.current == &gen->arena);
    cx->stackPool.current = arena;
    arena->next = NULL;

    if (gen->frame.flags & JSFRAME_YIELDING) {
        /* Yield cannot fail, throw or be called on closing. */
        JS_ASSERT(ok);
        JS_ASSERT(!cx->throwing);
        JS_ASSERT(gen->state == JSGEN_RUNNING);
        JS_ASSERT(op != JSGENOP_CLOSE);
        gen->frame.flags &= ~JSFRAME_YIELDING;
        gen->state = JSGEN_OPEN;
        *rval = gen->frame.rval;
        return JS_TRUE;
    }

    gen->state = JSGEN_CLOSED;

    if (ok) {
        /* Returned, explicitly or by falling off the end. */
        if (op == JSGENOP_CLOSE)
            return JS_TRUE;
        return js_ThrowStopIteration(cx, obj);
    }

    /*
     * An error, silent termination by branch callback or an exception.
     * Propagate the condition to the caller.
     */
    return JS_FALSE;
}

/*
 * Execute gen's close hook after the GC detects that the object has become
 * unreachable.
 */
JSBool
js_CloseGeneratorObject(JSContext *cx, JSGenerator *gen)
{
    /* We pass null as rval since SendToGenerator never uses it with CLOSE. */
    return SendToGenerator(cx, JSGENOP_CLOSE, gen->obj, gen, JSVAL_VOID, NULL);
}

/*
 * Common subroutine of generator_(next|send|throw|close) methods.
 */
static JSBool
generator_op(JSContext *cx, JSGeneratorOp op,
             JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSGenerator *gen;
    JSString *str;
    jsval arg;

    if (!JS_InstanceOf(cx, obj, &js_GeneratorClass, argv))
        return JS_FALSE;

    gen = (JSGenerator *) JS_GetPrivate(cx, obj);
    if (gen == NULL) {
        /* This happens when obj is the generator prototype. See bug 352885. */
        goto closed_generator;
    }

    switch (gen->state) {
      case JSGEN_NEWBORN:
        switch (op) {
          case JSGENOP_NEXT:
          case JSGENOP_THROW:
            break;

          case JSGENOP_SEND:
            if (!JSVAL_IS_VOID(argv[0])) {
                str = js_DecompileValueGenerator(cx, JSDVG_SEARCH_STACK,
                                                 argv[0], NULL);
                if (str) {
                    JS_ReportErrorNumberUC(cx, js_GetErrorMessage, NULL,
                                           JSMSG_BAD_GENERATOR_SEND,
                                           JSSTRING_CHARS(str));
                }
                return JS_FALSE;
            }
            break;

          default:
            JS_ASSERT(op == JSGENOP_CLOSE);
            gen->state = JSGEN_CLOSED;
            return JS_TRUE;
        }
        break;

      case JSGEN_OPEN:
        break;

      case JSGEN_RUNNING:
      case JSGEN_CLOSING:
        str = js_DecompileValueGenerator(cx, JSDVG_SEARCH_STACK, argv[-1],
                                         JS_GetFunctionId(gen->frame.fun));
        if (str) {
            JS_ReportErrorNumberUC(cx, js_GetErrorMessage, NULL,
                                   JSMSG_NESTING_GENERATOR,
                                   JSSTRING_CHARS(str));
        }
        return JS_FALSE;

      default:
        JS_ASSERT(gen->state == JSGEN_CLOSED);

      closed_generator:
        switch (op) {
          case JSGENOP_NEXT:
          case JSGENOP_SEND:
            return js_ThrowStopIteration(cx, obj);
          case JSGENOP_THROW:
            JS_SetPendingException(cx, argv[0]);
            return JS_FALSE;
          default:
            JS_ASSERT(op == JSGENOP_CLOSE);
            return JS_TRUE;
        }
    }

    arg = (op == JSGENOP_SEND || op == JSGENOP_THROW)
          ? argv[0]
          : JSVAL_VOID;
    if (!SendToGenerator(cx, op, obj, gen, arg, rval))
        return JS_FALSE;
    return JS_TRUE;
}

static JSBool
generator_send(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    return generator_op(cx, JSGENOP_SEND, obj, argc, argv, rval);
}

static JSBool
generator_next(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    return generator_op(cx, JSGENOP_NEXT, obj, argc, argv, rval);
}

static JSBool
generator_throw(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    return generator_op(cx, JSGENOP_THROW, obj, argc, argv, rval);
}

static JSBool
generator_close(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    return generator_op(cx, JSGENOP_CLOSE, obj, argc, argv, rval);
}

static JSFunctionSpec generator_methods[] = {
    {js_iterator_str, iterator_self,     0,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {js_next_str,     generator_next,    0,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {js_send_str,     generator_send,    1,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {js_throw_str,    generator_throw,   1,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {js_close_str,    generator_close,   0,JSPROP_READONLY|JSPROP_PERMANENT,0},
    {0,0,0,0,0}
};

#endif /* JS_HAS_GENERATORS */

JSObject *
js_InitIteratorClasses(JSContext *cx, JSObject *obj)
{
    JSObject *proto, *stop;

    /* Idempotency required: we initialize several things, possibly lazily. */
    if (!js_GetClassObject(cx, obj, JSProto_StopIteration, &stop))
        return NULL;
    if (stop)
        return stop;

    proto = JS_InitClass(cx, obj, NULL, &js_IteratorClass, Iterator, 2,
                         NULL, iterator_methods, NULL, NULL);
    if (!proto)
        return NULL;
    proto->slots[JSSLOT_ITER_STATE] = JSVAL_NULL;

#if JS_HAS_GENERATORS
    /* Initialize the generator internals if configured. */
    if (!JS_InitClass(cx, obj, NULL, &js_GeneratorClass, NULL, 0,
                      NULL, generator_methods, NULL, NULL)) {
        return NULL;
    }
#endif

    return JS_InitClass(cx, obj, NULL, &js_StopIterationClass, NULL, 0,
                        NULL, NULL, NULL, NULL);
}

JSBool
js_SpreadInit(JSContext *cx, jsval *vp)
{
    JSObject *array;

    array = js_NewArrayObject(cx, 0, NULL);
    if (!array)
        return JS_FALSE;
    *vp = OBJECT_TO_JSVAL(array);
    return JS_TRUE;
}

JSBool
js_SpreadPush(JSContext *cx, JSObject *array, jsval v)
{
    jsuint length;
    JSTempValueRooter tvr;
    JSBool ok;

    JS_PUSH_SINGLE_TEMP_ROOT(cx, v, &tvr);
    ok = js_GetLengthProperty(cx, array, &length) &&
         OBJ_DEFINE_PROPERTY(cx, array, INT_TO_JSID((jsint) length), v,
                             NULL, NULL, JSPROP_ENUMERATE, NULL);
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/* Append the values of the iterable in *vp from index start on. */
static JSBool
AppendValues(JSContext *cx, JSObject *array, jsval *vp, uintN start)
{
    JSTempValueRooter tvr;
    jsval v;
    uintN index;
    JSBool ok;

    if (!js_ValueToIterator(cx, JSITER_FOROF, vp))
        return JS_FALSE;
    for (index = 0; ; index++) {
        if (!js_CallIteratorNext(cx, JSVAL_TO_OBJECT(*vp), &v))
            return JS_FALSE;
        if (v == JSVAL_HOLE)
            return JS_TRUE;
        if (index < start)
            continue;
        JS_PUSH_SINGLE_TEMP_ROOT(cx, v, &tvr);
        ok = js_SpreadPush(cx, array, v);
        JS_POP_TEMP_ROOT(cx, &tvr);
        if (!ok)
            return JS_FALSE;
        if (index >= FOROF_LIMIT) {
            JS_ReportOutOfMemory(cx);
            return JS_FALSE;
        }
    }
}

JSBool
js_SpreadExpand(JSContext *cx, JSObject *array, jsval *vp)
{
    return AppendValues(cx, array, vp, 0);
}

JSBool
js_SliceFrom(JSContext *cx, jsval *vp, uintN start)
{
    JSObject *array;
    JSTempValueRooter tvr;
    JSBool ok;

    array = js_NewArrayObject(cx, 0, NULL);
    if (!array)
        return JS_FALSE;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, array, &tvr);
    ok = AppendValues(cx, array, vp, start);
    if (ok)
        *vp = OBJECT_TO_JSVAL(array);
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/* Is the property name one of the strings in the array exclude? */
static JSBool
IsExcluded(JSContext *cx, JSObject *exclude, jsid id, JSBool *foundp)
{
    jsuint length, i;
    jsval v;
    JSString *str;
    JSAtom *atom;

    *foundp = JS_FALSE;
    if (!exclude)
        return JS_TRUE;
    if (!js_GetLengthProperty(cx, exclude, &length))
        return JS_FALSE;
    for (i = 0; i < length && !*foundp; i++) {
        if (!OBJ_GET_PROPERTY(cx, exclude, INT_TO_JSID((jsint) i), &v))
            return JS_FALSE;
        if (JSVAL_IS_INT(v)) {
            *foundp = (id == INT_JSVAL_TO_JSID(v));
            continue;
        }
        str = js_ValueToString(cx, v);
        if (!str)
            return JS_FALSE;
        atom = js_AtomizeString(cx, str, 0);
        if (!atom)
            return JS_FALSE;
        *foundp = (id == ATOM_TO_JSID(atom));
    }
    return JS_TRUE;
}

/*
 * Define on target the own enumerable properties of the value in *vp that are
 * not named by exclude.  null, undefined and other primitives add nothing.
 */
JSBool
js_CopyProperties(JSContext *cx, JSObject *target, jsval *vp,
                  JSObject *exclude)
{
    JSObject *source;
    JSIdArray *ida;
    JSTempValueRooter tvr;
    JSBool ok, skip;
    jsval v;
    jsint i;

    if (JSVAL_IS_PRIMITIVE(*vp))
        return JS_TRUE;
    source = JSVAL_TO_OBJECT(*vp);
    ida = JS_Enumerate(cx, source);
    if (!ida)
        return JS_FALSE;
    ok = JS_TRUE;
    for (i = 0; ok && i < ida->length; i++) {
        ok = IsExcluded(cx, exclude, ida->vector[i], &skip);
        if (!ok || skip)
            continue;
        ok = OBJ_GET_PROPERTY(cx, source, ida->vector[i], &v);
        if (ok) {
            JS_PUSH_SINGLE_TEMP_ROOT(cx, v, &tvr);
            ok = OBJ_DEFINE_PROPERTY(cx, target, ida->vector[i], v, NULL, NULL,
                                     JSPROP_ENUMERATE, NULL);
            JS_POP_TEMP_ROOT(cx, &tvr);
        }
    }
    JS_DestroyIdArray(cx, ida);
    return ok;
}

/* Replace the object in *vp by a copy without the excluded properties. */
JSBool
js_ObjectRest(JSContext *cx, jsval *vp, JSObject *exclude)
{
    JSObject *target;
    JSTempValueRooter tvr;
    JSBool ok;

    target = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!target)
        return JS_FALSE;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, target, &tvr);
    ok = js_CopyProperties(cx, target, vp, exclude);
    if (ok)
        *vp = OBJECT_TO_JSVAL(target);
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/*
 * Classes.  The constructor is an ordinary function.  Instance fields are
 * kept on it as [key, initialiser] pairs in a hidden array.
 */
#define CLASS_FIELDS_NAME "%fields"

static JSBool
ClassKeyToId(JSContext *cx, jsval keyv, jsid *idp)
{
    JSAtom *atom;

    if (JSVAL_IS_INT(keyv)) {
        *idp = INT_TO_JSID(JSVAL_TO_INT(keyv));
        return JS_TRUE;
    }
    atom = js_ValueToStringAtom(cx, keyv);
    if (!atom)
        return JS_FALSE;
    *idp = ATOM_TO_JSID(atom);
    return JS_TRUE;
}

static JSBool
ClassPrototypeOf(JSContext *cx, JSObject *ctor, jsval *vp)
{
    return OBJ_GET_PROPERTY(cx, ctor,
                            ATOM_TO_JSID(cx->runtime->atomState
                                         .classPrototypeAtom),
                            vp);
}

/*
 * *parentp is the value after "extends", or null; it is overwritten, as it is
 * the stack slot that roots the new prototype.
 */
JSBool
js_ClassSetup(JSContext *cx, jsval *parentp, jsval ctorv, JSBool derived)
{
    JSObject *ctor, *parent, *proto, *base;
    jsval v;

    ctor = JSVAL_TO_OBJECT(ctorv);
    parent = base = NULL;
    if (derived && !JSVAL_IS_NULL(*parentp)) {
        if (!VALUE_IS_FUNCTION(cx, *parentp)) {
            js_ReportIsNotFunction(cx, parentp, JSV2F_CONSTRUCT);
            return JS_FALSE;
        }
        parent = JSVAL_TO_OBJECT(*parentp);
    }

    proto = js_NewObject(cx, &js_ObjectClass, NULL, OBJ_GET_PARENT(cx, ctor));
    if (!proto)
        return JS_FALSE;

    if (parent) {
        /* The parent stays reachable as the constructor's __proto__. */
        if (!js_SetProtoOrParent(cx, ctor, JSSLOT_PROTO, parent))
            return JS_FALSE;
        *parentp = OBJECT_TO_JSVAL(proto);
        if (!ClassPrototypeOf(cx, parent, &v))
            return JS_FALSE;
        if (!JSVAL_IS_PRIMITIVE(v))
            base = JSVAL_TO_OBJECT(v);
        if (!js_SetProtoOrParent(cx, proto, JSSLOT_PROTO, base))
            return JS_FALSE;
    } else {
        *parentp = OBJECT_TO_JSVAL(proto);
        if (derived && !js_SetProtoOrParent(cx, proto, JSSLOT_PROTO, NULL))
            return JS_FALSE;

        /*
         * A closure inherits from the compiled function object; a class
         * constructor inherits from Function.prototype.
         */
        if (!js_GetClassPrototype(cx, OBJ_GET_PARENT(cx, ctor),
                                  INT_TO_JSID(JSProto_Function), &base) ||
            !base ||
            !js_SetProtoOrParent(cx, ctor, JSSLOT_PROTO, base)) {
            return JS_FALSE;
        }
        base = NULL;
    }

    return js_SetClassPrototype(cx, ctor, proto,
                                JSPROP_PERMANENT | JSPROP_READONLY);
}

/* The field list of ctor itself, or null. */
static JSBool
ClassOwnFields(JSContext *cx, JSObject *ctor, JSObject **fieldsp)
{
    JSObject *holder;
    JSProperty *prop;
    JSAtom *atom;
    jsval v;

    *fieldsp = NULL;
    atom = js_Atomize(cx, CLASS_FIELDS_NAME, sizeof CLASS_FIELDS_NAME - 1, 0);
    if (!atom ||
        !OBJ_LOOKUP_PROPERTY(cx, ctor, ATOM_TO_JSID(atom), &holder, &prop)) {
        return JS_FALSE;
    }
    if (!prop)
        return JS_TRUE;
    OBJ_DROP_PROPERTY(cx, holder, prop);
    if (holder != ctor)
        return JS_TRUE;
    if (!OBJ_GET_PROPERTY(cx, ctor, ATOM_TO_JSID(atom), &v))
        return JS_FALSE;
    if (!JSVAL_IS_PRIMITIVE(v))
        *fieldsp = JSVAL_TO_OBJECT(v);
    return JS_TRUE;
}

JSBool
js_ClassDefineMember(JSContext *cx, jsval ctorv, jsval keyv, jsval value,
                     uintN kind)
{
    JSObject *ctor, *target, *fields, *pair, *funobj;
    jsval v, vec[2];
    jsuint length;
    jsid id;

    ctor = JSVAL_TO_OBJECT(ctorv);

    if (kind & CLASSMEMBER_FIELD) {
        if (kind & CLASSMEMBER_STATIC) {
            if (!js_InternalCall(cx, ctor, value, 0, NULL, &v) ||
                !ClassKeyToId(cx, keyv, &id)) {
                return JS_FALSE;
            }
            return OBJ_DEFINE_PROPERTY(cx, ctor, id, v, NULL, NULL,
                                       JSPROP_ENUMERATE, NULL);
        }

        /* A parent's list is visible through __proto__: make our own. */
        if (!ClassOwnFields(cx, ctor, &fields))
            return JS_FALSE;
        if (!fields) {
            fields = js_NewArrayObject(cx, 0, NULL);
            if (!fields ||
                !JS_DefineProperty(cx, ctor, CLASS_FIELDS_NAME,
                                   OBJECT_TO_JSVAL(fields), NULL, NULL, 0)) {
                return JS_FALSE;
            }
        }
        vec[0] = keyv;
        vec[1] = value;
        pair = js_NewArrayObject(cx, 2, vec);
        if (!pair || !js_GetLengthProperty(cx, fields, &length))
            return JS_FALSE;
        v = OBJECT_TO_JSVAL(pair);
        return OBJ_SET_PROPERTY(cx, fields, INT_TO_JSID((jsint) length), &v);
    }

    if (kind & CLASSMEMBER_STATIC) {
        target = ctor;
    } else {
        if (!ClassPrototypeOf(cx, ctor, &v))
            return JS_FALSE;
        target = JSVAL_TO_OBJECT(v);
    }
    if (!ClassKeyToId(cx, keyv, &id))
        return JS_FALSE;

    if (kind & (CLASSMEMBER_GETTER | CLASSMEMBER_SETTER)) {
        funobj = JSVAL_TO_OBJECT(value);
        return OBJ_DEFINE_PROPERTY(cx, target, id, JSVAL_VOID,
                                   (kind & CLASSMEMBER_GETTER)
                                   ? (JSPropertyOp) funobj : NULL,
                                   (kind & CLASSMEMBER_SETTER)
                                   ? (JSPropertyOp) funobj : NULL,
                                   ((kind & CLASSMEMBER_GETTER)
                                    ? JSPROP_GETTER : JSPROP_SETTER)
                                   | JSPROP_SHARED,
                                   NULL);
    }
    return OBJ_DEFINE_PROPERTY(cx, target, id, value, NULL, NULL, 0, NULL);
}

/* Give a new instance the fields that ctor itself declares. */
static JSBool
ClassInitFields(JSContext *cx, JSObject *ctor, JSObject *obj)
{
    JSObject *fields, *pair;
    jsval v, key, thunk;
    jsuint i, length;
    jsid id;

    if (!ClassOwnFields(cx, ctor, &fields))
        return JS_FALSE;
    if (!fields)
        return JS_TRUE;
    if (!js_GetLengthProperty(cx, fields, &length))
        return JS_FALSE;
    for (i = 0; i < length; i++) {
        if (!OBJ_GET_PROPERTY(cx, fields, INT_TO_JSID((jsint) i), &v))
            return JS_FALSE;
        pair = JSVAL_TO_OBJECT(v);
        if (!OBJ_GET_PROPERTY(cx, pair, INT_TO_JSID(0), &key) ||
            !OBJ_GET_PROPERTY(cx, pair, INT_TO_JSID(1), &thunk) ||
            !js_InternalCall(cx, obj, thunk, 0, NULL, &v)) {
            return JS_FALSE;
        }
        cx->weakRoots.lastInternalResult = v;
        if (!ClassKeyToId(cx, key, &id) ||
            !OBJ_DEFINE_PROPERTY(cx, obj, id, v, NULL, NULL,
                                 JSPROP_ENUMERATE, NULL)) {
            return JS_FALSE;
        }
    }
    return JS_TRUE;
}

/* What follows super(...): adopt a native parent's result, then fields. */
JSBool
js_ClassSuperInit(JSContext *cx, JSStackFrame *fp, jsval *rvalp)
{
    static const char *const errorProps[] = {
        "message", "fileName", "lineNumber", "stack"
    };
    JSObject *thisp, *result;
    jsval v;
    uintN i;

    thisp = fp->thisp;
    if (!JSVAL_IS_PRIMITIVE(*rvalp) && JSVAL_TO_OBJECT(*rvalp) != thisp) {
        result = JSVAL_TO_OBJECT(*rvalp);
        if (OBJ_GET_CLASS(cx, result) == &js_ErrorClass) {
            for (i = 0; i < JS_ARRAY_LENGTH(errorProps); i++) {
                if (!JS_GetProperty(cx, result, errorProps[i], &v) ||
                    !JS_DefineProperty(cx, thisp, errorProps[i], v,
                                       NULL, NULL, 0)) {
                    return JS_FALSE;
                }
            }
        } else if (OBJ_GET_CLASS(cx, result) == &js_ArrayClass) {
            jsuint n, length;

            /* Array(...) built the elements on an object of its own. */
            if (!js_GetLengthProperty(cx, result, &length))
                return JS_FALSE;
            for (n = 0; n < length; n++) {
                JSBool found;

                if (!JS_HasElement(cx, result, (jsint) n, &found))
                    return JS_FALSE;
                if (found &&
                    (!JS_GetElement(cx, result, (jsint) n, &v) ||
                     !JS_DefineElement(cx, thisp, (jsint) n, v, NULL, NULL,
                                       JSPROP_ENUMERATE))) {
                    return JS_FALSE;
                }
            }
            if (!js_NewNumberValue(cx, (jsdouble) length, &v) ||
                !JS_DefineProperty(cx, thisp, "length", v, NULL, NULL, 0)) {
                return JS_FALSE;
            }
        }
    }
    *rvalp = OBJECT_TO_JSVAL(thisp);
    return ClassInitFields(cx, JSVAL_TO_OBJECT(fp->argv[-2]), thisp);
}

JSBool
js_ClassEnter(JSContext *cx, JSStackFrame *fp, uintN flags)
{
    JSObject *callee, *proto, *obj;
    jsval v, parentv, rval;

    callee = JSVAL_TO_OBJECT(fp->argv[-2]);

    if (!(fp->flags & JSFRAME_CONSTRUCTING)) {
        /* Only super() may call us: this must already be an instance. */
        if (!ClassPrototypeOf(cx, callee, &v))
            return JS_FALSE;
        proto = JSVAL_IS_PRIMITIVE(v) ? NULL : JSVAL_TO_OBJECT(v);
        obj = fp->thisp;
        while (obj && (obj = OBJ_GET_PROTO(cx, obj)) != NULL && obj != proto)
            continue;
        if (!proto || !obj) {
            JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                                 JSMSG_CLASS_NEEDS_NEW);
            return JS_FALSE;
        }
    }

    if (!(flags & CLASSENTER_DERIVED))
        return ClassInitFields(cx, callee, fp->thisp);

    if (flags & CLASSENTER_DEFAULT) {
        /* constructor(...args) { super(...args); } */
        obj = OBJ_GET_PROTO(cx, callee);
        parentv = OBJECT_TO_JSVAL(obj);
        if (!obj || !VALUE_IS_FUNCTION(cx, parentv))
            return ClassInitFields(cx, callee, fp->thisp);
        if (!js_InternalInvoke(cx, fp->thisp, parentv, 0, fp->argc, fp->argv,
                               &rval)) {
            return JS_FALSE;
        }
        cx->weakRoots.lastInternalResult = rval;
        return js_ClassSuperInit(cx, fp, &rval);
    }
    return JS_TRUE;
}

/*
 * Find the accessor behind super[key], if there is one.  *getterp and
 * *setterp receive the script functions of a scripted accessor.
 */
static JSBool
SuperAccessor(JSContext *cx, JSObject *base, jsid id, JSBool *accessorp,
              jsval *getterp, jsval *setterp)
{
    JSObject *holder;
    JSProperty *prop;

    *accessorp = JS_FALSE;
    *getterp = *setterp = JSVAL_VOID;
    if (!OBJ_LOOKUP_PROPERTY(cx, base, id, &holder, &prop))
        return JS_FALSE;
    if (!prop)
        return JS_TRUE;
    if (OBJ_IS_NATIVE(holder)) {
        JSScopeProperty *sprop = (JSScopeProperty *) prop;

        if (sprop->attrs & (JSPROP_GETTER | JSPROP_SETTER)) {
            *accessorp = JS_TRUE;
            if (sprop->attrs & JSPROP_GETTER)
                *getterp = OBJECT_TO_JSVAL((JSObject *) sprop->getter);
            if (sprop->attrs & JSPROP_SETTER)
                *setterp = OBJECT_TO_JSVAL((JSObject *) sprop->setter);
        }
    }
    OBJ_DROP_PROPERTY(cx, holder, prop);
    return JS_TRUE;
}

JSBool
js_SuperGet(JSContext *cx, JSStackFrame *fp, jsval *basep, jsval keyv)
{
    JSObject *base;
    JSBool accessor;
    jsval getter, setter;
    jsid id;

    base = js_ValueToNonNullObject(cx, *basep);
    if (!base || !ClassKeyToId(cx, keyv, &id) ||
        !SuperAccessor(cx, base, id, &accessor, &getter, &setter)) {
        return JS_FALSE;
    }
    if (!accessor)
        return OBJ_GET_PROPERTY(cx, base, id, basep);
    if (getter == JSVAL_VOID) {
        *basep = JSVAL_VOID;
        return JS_TRUE;
    }
    return js_InternalCall(cx, fp->thisp, getter, 0, NULL, basep);
}

JSBool
js_SuperSet(JSContext *cx, JSStackFrame *fp, jsval basev, jsval keyv,
            jsval value)
{
    JSObject *base;
    JSBool accessor;
    jsval getter, setter, v;
    jsid id;

    base = js_ValueToNonNullObject(cx, basev);
    if (!base || !ClassKeyToId(cx, keyv, &id) ||
        !SuperAccessor(cx, base, id, &accessor, &getter, &setter)) {
        return JS_FALSE;
    }
    if (!accessor) {
        v = value;
        return OBJ_SET_PROPERTY(cx, fp->thisp, id, &v);
    }
    if (setter == JSVAL_VOID)
        return JS_TRUE;
    return js_InternalCall(cx, fp->thisp, setter, 1, &value, &v);
}

/*
 * Async functions.  The body is a generator that yields what it awaits, and
 * {"%ret": value} for "return value"; closing it then runs finally blocks.
 * The driver is kept on the global object.
 */
static const char asyncDriverSource[] =
    "var P = Promise;"
    "return new P(function (res, rej) {"
    "  function step(m, a) {"
    "    var y;"
    "    try {"
    "      y = g[m](a);"
    "      if (y !== null && typeof y == 'object' &&"
    "          Object.prototype.hasOwnProperty.call(y, '%ret')) {"
    "        g.close();"
    "        res(y['%ret']);"
    "        return;"
    "      }"
    "      P.resolve(y).then(function (v) { step('send', v); },"
    "                        function (e) { step('throw', e); });"
    "    } catch (e) {"
    "      if (e === StopIteration) res(void 0); else rej(e);"
    "    }"
    "  }"
    "  step('send', void 0);"
    "});";

#define ASYNC_DRIVER_NAME "%async"

JSBool
js_RunAsync(JSContext *cx, JSObject *generator, jsval *rvalp)
{
    static const char *const argNames[] = { "g" };
    JSObject *global, *parent;
    JSFunction *fun;
    jsval driver, arg;

    /* Root the generator while the driver is looked up or compiled. */
    arg = *rvalp = OBJECT_TO_JSVAL(generator);

    global = cx->fp->scopeChain;
    while ((parent = OBJ_GET_PARENT(cx, global)) != NULL)
        global = parent;

    if (!JS_GetProperty(cx, global, ASYNC_DRIVER_NAME, &driver))
        return JS_FALSE;
    if (JSVAL_IS_VOID(driver)) {
        fun = JS_CompileFunction(cx, global, NULL, 1,
                                 (const char **) argNames, asyncDriverSource,
                                 strlen(asyncDriverSource), "async", 1);
        if (!fun)
            return JS_FALSE;
        driver = OBJECT_TO_JSVAL(JS_GetFunctionObject(fun));
        if (!JS_DefineProperty(cx, global, ASYNC_DRIVER_NAME, driver,
                               NULL, NULL, 0)) {
            return JS_FALSE;
        }
    }
    return js_InternalCall(cx, global, driver, 1, &arg, rvalp);
}

JSBool
js_MarkAsyncResult(JSContext *cx, jsval *vp)
{
    JSObject *obj;

    obj = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!obj || !JS_DefineProperty(cx, obj, "%ret", *vp, NULL, NULL,
                                   JSPROP_ENUMERATE)) {
        return JS_FALSE;
    }
    *vp = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}
