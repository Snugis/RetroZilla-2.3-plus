/* -*- Mode: C; tab-width: 8; indent-tabs-mode: nil; c-basic-offset: 4 -*-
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
 * ***** END LICENSE BLOCK ***** */

/*
 * JSON.parse / JSON.stringify (ECMA-262 5th edition, section 15.12),
 * implemented for the SpiderMonkey engine of Gecko 1.8 (JS 1.7 API).
 */

#include "jsstddef.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "jstypes.h"
#include "jsutil.h"
#include "jsapi.h"
#include "jsarray.h"
#include "jsatom.h"
#include "jsbool.h"
#include "jscntxt.h"
#include "jsconfig.h"
#include "jsdtoa.h"
#include "jslock.h"
#include "jsnum.h"
#include "jsobj.h"
#include "jsstr.h"
#include "json.h"

/* ------------------------------------------------------------------ */
/* Growable UTF-16 buffer, used both while parsing and stringifying.   */

/*
 * parse and stringify recurse once per nesting level on the C stack, so the
 * depth has to be bounded: without a limit, input such as 30000 '[' in a row
 * overflows the stack and kills the process.  Embedders need not set
 * cx->stackLimit, so JS_CHECK_STACK_SIZE alone is not enough.
 */
#define JSON_MAX_DEPTH 3000

static JSBool
json_check_depth(JSContext *cx, size_t depth)
{
    int stackDummy;

    if (depth >= JSON_MAX_DEPTH || !JS_CHECK_STACK_SIZE(cx, stackDummy)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_OVER_RECURSED);
        return JS_FALSE;
    }
    return JS_TRUE;
}

typedef struct JSONBuf {
    jschar *chars;
    size_t  length;
    size_t  capacity;
} JSONBuf;

static JSBool
jsonbuf_grow(JSContext *cx, JSONBuf *buf, size_t extra)
{
    size_t needed, capacity;
    jschar *chars;

    if (extra > (size_t)-1 - buf->length - 1)
        return JS_FALSE;
    needed = buf->length + extra + 1;
    if (needed <= buf->capacity)
        return JS_TRUE;

    capacity = buf->capacity ? buf->capacity : 64;
    while (capacity < needed) {
        if (capacity > ((size_t)-1) / 2)
            return JS_FALSE;
        capacity *= 2;
    }

    chars = (jschar *) JS_realloc(cx, buf->chars, capacity * sizeof(jschar));
    if (!chars) {
        JS_ReportOutOfMemory(cx);
        return JS_FALSE;
    }
    buf->chars = chars;
    buf->capacity = capacity;
    return JS_TRUE;
}

static JSBool
jsonbuf_putc(JSContext *cx, JSONBuf *buf, jschar c)
{
    if (!jsonbuf_grow(cx, buf, 1))
        return JS_FALSE;
    buf->chars[buf->length++] = c;
    return JS_TRUE;
}

static JSBool
jsonbuf_write(JSContext *cx, JSONBuf *buf, const jschar *s, size_t n)
{
    if (n == 0)
        return JS_TRUE;
    if (!jsonbuf_grow(cx, buf, n))
        return JS_FALSE;
    memcpy(buf->chars + buf->length, s, n * sizeof(jschar));
    buf->length += n;
    return JS_TRUE;
}

static JSBool
jsonbuf_puts(JSContext *cx, JSONBuf *buf, const char *s)
{
    while (*s) {
        if (!jsonbuf_putc(cx, buf, (jschar)(unsigned char)*s))
            return JS_FALSE;
        s++;
    }
    return JS_TRUE;
}

static const jschar json_empty_chars[] = { 0 };

/* ------------------------------------------------------------------ */
/* JSON.parse                                                          */

typedef struct JSONParser {
    JSContext    *cx;
    const jschar *chars;
    size_t        length;
    size_t        index;
    size_t        depth;        /* arrays and objects currently open */
} JSONParser;

static JSBool
json_parse_error(JSContext *cx)
{
    JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL, JSMSG_JSON_BAD_PARSE);
    return JS_FALSE;
}

static void
json_skip_ws(JSONParser *jp)
{
    while (jp->index < jp->length) {
        jschar c = jp->chars[jp->index];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            jp->index++;
        else
            break;
    }
}

static JSBool json_parse_value(JSONParser *jp, jsval *vp);

/* Parses a JSON string literal at jp->index (the opening '"' is next). */
static JSBool
json_parse_string(JSONParser *jp, jsval *vp)
{
    JSContext *cx = jp->cx;
    JSONBuf buf;
    jschar c;
    JSString *str;

    buf.chars = NULL;
    buf.length = 0;
    buf.capacity = 0;

    if (jp->index >= jp->length || jp->chars[jp->index] != '"')
        return json_parse_error(cx);
    jp->index++;

    while (jp->index < jp->length) {
        c = jp->chars[jp->index++];
        if (c == '"') {
            str = JS_NewUCStringCopyN(cx,
                                      buf.chars ? buf.chars : json_empty_chars,
                                      buf.length);
            JS_free(cx, buf.chars);
            if (!str)
                return JS_FALSE;
            *vp = STRING_TO_JSVAL(str);
            return JS_TRUE;
        }
        if (c == '\\') {
            if (jp->index >= jp->length)
                break;
            c = jp->chars[jp->index++];
            switch (c) {
              case '"':  c = '"';  break;
              case '\\': c = '\\'; break;
              case '/':  c = '/';  break;
              case 'b':  c = '\b'; break;
              case 'f':  c = '\f'; break;
              case 'n':  c = '\n'; break;
              case 'r':  c = '\r'; break;
              case 't':  c = '\t'; break;
              case 'u': {
                  jschar u = 0;
                  int i;
                  if (jp->length - jp->index < 4)
                      goto bad;
                  for (i = 0; i < 4; i++) {
                      jschar h = jp->chars[jp->index++];
                      u = (jschar)(u << 4);
                      if (h >= '0' && h <= '9')
                          u = (jschar)(u | (h - '0'));
                      else if (h >= 'a' && h <= 'f')
                          u = (jschar)(u | (h - 'a' + 10));
                      else if (h >= 'A' && h <= 'F')
                          u = (jschar)(u | (h - 'A' + 10));
                      else
                          goto bad;
                  }
                  c = u;
                  break;
              }
              default:
                goto bad;
            }
        } else if (c < 0x20) {
            goto bad;
        }
        if (!jsonbuf_putc(cx, &buf, c)) {
            JS_free(cx, buf.chars);
            return JS_FALSE;
        }
    }

  bad:
    JS_free(cx, buf.chars);
    return json_parse_error(cx);
}

/* Parses a JSON number at jp->index. */
static JSBool
json_parse_number(JSONParser *jp, jsval *vp)
{
    JSContext *cx = jp->cx;
    const jschar *chars = jp->chars;
    size_t length = jp->length, i = jp->index, start = i;
    const jschar *ep;
    jsdouble d;

    if (i < length && chars[i] == '-')
        i++;
    if (i >= length)
        return json_parse_error(cx);
    if (chars[i] == '0') {
        i++;
    } else if (chars[i] >= '1' && chars[i] <= '9') {
        i++;
        while (i < length && chars[i] >= '0' && chars[i] <= '9')
            i++;
    } else {
        return json_parse_error(cx);
    }
    if (i < length && chars[i] == '.') {
        i++;
        if (i >= length || chars[i] < '0' || chars[i] > '9')
            return json_parse_error(cx);
        while (i < length && chars[i] >= '0' && chars[i] <= '9')
            i++;
    }
    if (i < length && (chars[i] == 'e' || chars[i] == 'E')) {
        i++;
        if (i < length && (chars[i] == '+' || chars[i] == '-'))
            i++;
        if (i >= length || chars[i] < '0' || chars[i] > '9')
            return json_parse_error(cx);
        while (i < length && chars[i] >= '0' && chars[i] <= '9')
            i++;
    }

    if (!js_strtod(cx, chars + start, &ep, &d) || (size_t)(ep - chars) != i)
        return json_parse_error(cx);
    jp->index = i;
    return js_NewNumberValue(cx, d, vp);
}

/* Parses a JSON array at jp->index (the '[' is next). */
static JSBool
json_parse_array(JSONParser *jp, jsval *vp)
{
    JSContext *cx = jp->cx;
    JSObject *array;
    jsint index = 0;
    jsval val[1];
    JSTempValueRooter tvrElement, tvrValue;

    jp->index++;                        /* consume '[' */
    array = JS_NewArrayObject(cx, 0, NULL);
    if (!array)
        return JS_FALSE;
    *vp = OBJECT_TO_JSVAL(array);

    json_skip_ws(jp);
    if (jp->index < jp->length && jp->chars[jp->index] == ']') {
        jp->index++;
        return JS_TRUE;
    }

    for (;;) {
        json_skip_ws(jp);
        val[0] = JSVAL_VOID;
        JS_PUSH_TEMP_ROOT(cx, 1, val, &tvrValue);
        if (!json_parse_value(jp, &val[0])) {
            JS_POP_TEMP_ROOT(cx, &tvrValue);
            return JS_FALSE;
        }
        JS_POP_TEMP_ROOT(cx, &tvrValue);

        JS_PUSH_TEMP_ROOT(cx, 1, val, &tvrElement);
        if (!JS_SetElement(cx, array, index++, &val[0])) {
            JS_POP_TEMP_ROOT(cx, &tvrElement);
            return JS_FALSE;
        }
        JS_POP_TEMP_ROOT(cx, &tvrElement);

        json_skip_ws(jp);
        if (jp->index < jp->length && jp->chars[jp->index] == ',') {
            jp->index++;
            continue;
        }
        if (jp->index < jp->length && jp->chars[jp->index] == ']') {
            jp->index++;
            return JS_TRUE;
        }
        return json_parse_error(cx);
    }
}

/* Parses a JSON object at jp->index (the '{' is next). */
static JSBool
json_parse_object(JSONParser *jp, jsval *vp)
{
    JSContext *cx = jp->cx;
    JSObject *obj;
    jsval val[2];
    JSTempValueRooter tvr;
    const jschar *nameChars;
    size_t nameLength;

    jp->index++;                        /* consume '{' */
    obj = JS_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!obj)
        return JS_FALSE;
    *vp = OBJECT_TO_JSVAL(obj);

    json_skip_ws(jp);
    if (jp->index < jp->length && jp->chars[jp->index] == '}') {
        jp->index++;
        return JS_TRUE;
    }

    val[0] = JSVAL_VOID;
    val[1] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 2, val, &tvr);

    for (;;) {
        json_skip_ws(jp);
        if (jp->index >= jp->length || jp->chars[jp->index] != '"') {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return json_parse_error(cx);
        }
        if (!json_parse_string(jp, &val[0])) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }
        json_skip_ws(jp);
        if (jp->index >= jp->length || jp->chars[jp->index] != ':') {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return json_parse_error(cx);
        }
        jp->index++;
        json_skip_ws(jp);
        val[1] = JSVAL_VOID;
        if (!json_parse_value(jp, &val[1])) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }

        nameChars = JS_GetStringChars(JSVAL_TO_STRING(val[0]));
        nameLength = JS_GetStringLength(JSVAL_TO_STRING(val[0]));
        if (!JS_DefineUCProperty(cx, obj, nameChars, nameLength, val[1],
                                 NULL, NULL, JSPROP_ENUMERATE)) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }

        json_skip_ws(jp);
        if (jp->index < jp->length && jp->chars[jp->index] == ',') {
            jp->index++;
            continue;
        }
        if (jp->index < jp->length && jp->chars[jp->index] == '}') {
            jp->index++;
            break;
        }
        JS_POP_TEMP_ROOT(cx, &tvr);
        return json_parse_error(cx);
    }

    JS_POP_TEMP_ROOT(cx, &tvr);
    return JS_TRUE;
}

static JSBool
json_parse_value(JSONParser *jp, jsval *vp)
{
    jschar c;

    json_skip_ws(jp);
    if (jp->index >= jp->length)
        return json_parse_error(jp->cx);

    c = jp->chars[jp->index];
    switch (c) {
      case '{':
      case '[': {
        JSBool ok;

        if (!json_check_depth(jp->cx, jp->depth))
            return JS_FALSE;
        jp->depth++;
        ok = (c == '{') ? json_parse_object(jp, vp) : json_parse_array(jp, vp);
        jp->depth--;
        return ok;
      }
      case '"':
        return json_parse_string(jp, vp);
      case 't':
        if (jp->length - jp->index >= 4 &&
            jp->chars[jp->index + 1] == 'r' &&
            jp->chars[jp->index + 2] == 'u' &&
            jp->chars[jp->index + 3] == 'e') {
            jp->index += 4;
            *vp = JSVAL_TRUE;
            return JS_TRUE;
        }
        return json_parse_error(jp->cx);
      case 'f':
        if (jp->length - jp->index >= 5 &&
            jp->chars[jp->index + 1] == 'a' &&
            jp->chars[jp->index + 2] == 'l' &&
            jp->chars[jp->index + 3] == 's' &&
            jp->chars[jp->index + 4] == 'e') {
            jp->index += 5;
            *vp = JSVAL_FALSE;
            return JS_TRUE;
        }
        return json_parse_error(jp->cx);
      case 'n':
        if (jp->length - jp->index >= 4 &&
            jp->chars[jp->index + 1] == 'u' &&
            jp->chars[jp->index + 2] == 'l' &&
            jp->chars[jp->index + 3] == 'l') {
            jp->index += 4;
            *vp = JSVAL_NULL;
            return JS_TRUE;
        }
        return json_parse_error(jp->cx);
      default:
        return json_parse_number(jp, vp);
    }
}

/*
 * ECMA-262 5th ed. 15.12.2 step 2: the "Walk" performed by the reviver.
 *
 * The walk itself is a tiny JS helper that is compiled on demand: it needs
 * property deletion and enumeration, which are much simpler to express in
 * script than through the JS 1.7 C API.
 */
static const char json_reviver_src[] =
    "(function (root, reviver) {\n"
    "    function walk(holder, name) {\n"
    "        var val = holder[name], keys, i, len, ne;\n"
    "        if (val !== null && typeof val === \"object\") {\n"
    "            if (Array.isArray(val)) {\n"
    "                for (i = 0, len = val.length; i < len; i++) {\n"
    "                    ne = walk(val, String(i));\n"
    "                    if (ne === undefined) delete val[i];\n"
    "                    else val[i] = ne;\n"
    "                }\n"
    "            } else {\n"
    "                keys = Object.keys(val);\n"
    "                for (i = 0; i < keys.length; i++) {\n"
    "                    ne = walk(val, keys[i]);\n"
    "                    if (ne === undefined) delete val[keys[i]];\n"
    "                    else val[keys[i]] = ne;\n"
    "                }\n"
    "            }\n"
    "        }\n"
    "        return reviver.call(holder, name, val);\n"
    "    }\n"
    "    return walk({ \"\": root }, \"\");\n"
    "})\n";

static JSBool
json_revive(JSContext *cx, JSObject *scope, jsval val, jsval reviver,
            jsval *rval)
{
    JSScript *script;
    jsval args[2], fn[1];
    JSTempValueRooter tvrScript, tvrFn, tvrArgs;
    JSBool ok;

    script = JS_CompileScript(cx, scope, json_reviver_src,
                              sizeof(json_reviver_src) - 1, "json-reviver", 1);
    if (!script)
        return JS_FALSE;

    fn[0] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT_SCRIPT(cx, script, &tvrScript);
    JS_PUSH_TEMP_ROOT(cx, 1, fn, &tvrFn);
    ok = JS_ExecuteScript(cx, scope, script, &fn[0]);
    JS_POP_TEMP_ROOT(cx, &tvrScript);

    if (ok) {
        args[0] = val;
        args[1] = reviver;
        JS_PUSH_TEMP_ROOT(cx, 2, args, &tvrArgs);
        ok = JS_CallFunctionValue(cx, scope, fn[0], 2, args, rval);
        JS_POP_TEMP_ROOT(cx, &tvrArgs);
    }
    JS_POP_TEMP_ROOT(cx, &tvrFn);
    return ok;
}

static JSBool
json_parse(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSString *text;
    JSONParser jp;
    jsval val[1];
    JSTempValueRooter tvrText, tvrVal;

    if (argc == 0)
        return json_parse_error(cx);

    text = JS_ValueToString(cx, argv[0]);
    if (!text)
        return JS_FALSE;

    JS_PUSH_TEMP_ROOT_STRING(cx, text, &tvrText);
    jp.cx = cx;
    jp.chars = JS_GetStringChars(text);
    jp.length = JS_GetStringLength(text);
    jp.index = 0;
    jp.depth = 0;

    val[0] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 1, val, &tvrVal);
    if (!json_parse_value(&jp, &val[0])) {
        JS_POP_TEMP_ROOT(cx, &tvrVal);
        JS_POP_TEMP_ROOT(cx, &tvrText);
        return JS_FALSE;
    }
    json_skip_ws(&jp);
    if (jp.index != jp.length) {
        JS_POP_TEMP_ROOT(cx, &tvrVal);
        JS_POP_TEMP_ROOT(cx, &tvrText);
        return json_parse_error(cx);
    }

    /* ECMA-262 5th ed. 15.12.2: run the reviver, if one was supplied. */
    if (argc >= 2 && JSVAL_IS_OBJECT(argv[1]) && argv[1] != JSVAL_NULL &&
        JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(argv[1]))) {
        if (!json_revive(cx, obj, val[0], argv[1], &val[0])) {
            JS_POP_TEMP_ROOT(cx, &tvrVal);
            JS_POP_TEMP_ROOT(cx, &tvrText);
            return JS_FALSE;
        }
    }

    JS_POP_TEMP_ROOT(cx, &tvrVal);
    JS_POP_TEMP_ROOT(cx, &tvrText);

    *rval = val[0];
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* JSON.stringify                                                      */

static const jschar json_hex_digits[] = {
    '0', '1', '2', '3', '4', '5', '6', '7',
    '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
};

static JSBool
json_quote(JSContext *cx, JSONBuf *buf, JSString *str)
{
    const jschar *chars;
    size_t length, i;

    if (!jsonbuf_putc(cx, buf, '"'))
        return JS_FALSE;
    chars = JS_GetStringChars(str);
    length = JS_GetStringLength(str);
    for (i = 0; i < length; i++) {
        jschar c = chars[i];
        switch (c) {
          case '"':
            if (!jsonbuf_puts(cx, buf, "\\\""))
                return JS_FALSE;
            break;
          case '\\':
            if (!jsonbuf_puts(cx, buf, "\\\\"))
                return JS_FALSE;
            break;
          case '\b':
            if (!jsonbuf_puts(cx, buf, "\\b"))
                return JS_FALSE;
            break;
          case '\f':
            if (!jsonbuf_puts(cx, buf, "\\f"))
                return JS_FALSE;
            break;
          case '\n':
            if (!jsonbuf_puts(cx, buf, "\\n"))
                return JS_FALSE;
            break;
          case '\r':
            if (!jsonbuf_puts(cx, buf, "\\r"))
                return JS_FALSE;
            break;
          case '\t':
            if (!jsonbuf_puts(cx, buf, "\\t"))
                return JS_FALSE;
            break;
          default:
            if (c < 0x20) {
                char esc[7];
                esc[0] = '\\';
                esc[1] = 'u';
                esc[2] = '0';
                esc[3] = '0';
                esc[4] = (char)json_hex_digits[(c >> 4) & 0xF];
                esc[5] = (char)json_hex_digits[c & 0xF];
                esc[6] = '\0';
                if (!jsonbuf_puts(cx, buf, esc))
                    return JS_FALSE;
            } else {
                if (!jsonbuf_putc(cx, buf, c))
                    return JS_FALSE;
            }
            break;
        }
    }
    return jsonbuf_putc(cx, buf, '"');
}

static JSBool
json_quote_number(JSContext *cx, JSONBuf *buf, jsdouble d)
{
    char numBuf[DTOSTR_STANDARD_BUFFER_SIZE];
    char *numStr;

    if (JSDOUBLE_IS_NaN(d) || !JSDOUBLE_IS_FINITE(d))
        return jsonbuf_puts(cx, buf, "null");
    if (JSDOUBLE_IS_NEGZERO(d))
        return jsonbuf_putc(cx, buf, '0');
    numStr = JS_dtostr(numBuf, sizeof numBuf, DTOSTR_STANDARD, 0, d);
    if (!numStr)
        return jsonbuf_puts(cx, buf, "null");
    return jsonbuf_puts(cx, buf, numStr);
}

typedef struct JSONStringifier {
    JSContext *cx;
    JSObject  *replacer;      /* array of whitelisted property names, or NULL */
    jsval      replacerFn;    /* replacer function, or JSVAL_VOID */
    jschar    *gap;           /* indentation string, or NULL */
    size_t     gapLength;
    JSObject  *stack;         /* JS array used for cycle detection */
    jsuint     stackDepth;
    JSONBuf    out;
} JSONStringifier;

static JSBool
json_indent(JSONStringifier *jss, size_t depth)
{
    size_t i;

    if (jss->gapLength == 0)
        return JS_TRUE;
    if (!jsonbuf_putc(jss->cx, &jss->out, '\n'))
        return JS_FALSE;
    for (i = 0; i < depth; i++) {
        if (!jsonbuf_write(jss->cx, &jss->out, jss->gap, jss->gapLength))
            return JS_FALSE;
    }
    return JS_TRUE;
}

/*
 * ECMA-262 5th ed. 15.12.3 step 2: if the value is an object with a callable
 * toJSON property, call it with the property's key and serialize the result.
 */
static JSBool
json_apply_toJSON(JSONStringifier *jss, JSObject *obj, jsval key, jsval *valp)
{
    JSContext *cx = jss->cx;
    jsval toJSON, args[1], rval;
    JSTempValueRooter tvr;

    if (!JS_GetProperty(cx, obj, "toJSON", &toJSON))
        return JS_FALSE;
    if (JSVAL_IS_PRIMITIVE(toJSON) ||
        !JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(toJSON))) {
        return JS_TRUE;
    }

    args[0] = key;
    JS_PUSH_TEMP_ROOT(cx, 1, args, &tvr);
    if (!JS_CallFunctionValue(cx, obj, toJSON, 1, args, &rval)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    *valp = rval;
    return JS_TRUE;
}

/*
 * ECMA-262 5th ed. 15.12.3 step 3: call the replacer function, if any, with
 * (key, value) and the holder object as its this value.
 */
static JSBool
json_apply_replacer(JSONStringifier *jss, JSObject *holder, jsval key,
                    jsval *valp)
{
    JSContext *cx = jss->cx;
    jsval args[2], rval;
    JSTempValueRooter tvr;

    if (JSVAL_IS_VOID(jss->replacerFn))
        return JS_TRUE;

    args[0] = key;
    args[1] = *valp;
    JS_PUSH_TEMP_ROOT(cx, 2, args, &tvr);
    if (!JS_CallFunctionValue(cx, holder, jss->replacerFn, 2, args, &rval)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    *valp = rval;
    return JS_TRUE;
}

/* Applies toJSON() and then the replacer function to *valp. */
static JSBool
json_prepare_value(JSONStringifier *jss, JSObject *holder, jsval key,
                   jsval *valp)
{
    if (JSVAL_IS_OBJECT(*valp) && *valp != JSVAL_NULL) {
        if (!json_apply_toJSON(jss, JSVAL_TO_OBJECT(*valp), key, valp))
            return JS_FALSE;
    }
    return json_apply_replacer(jss, holder, key, valp);
}

static JSBool
json_stack_push(JSONStringifier *jss, JSObject *obj)
{
    JSContext *cx = jss->cx;
    jsuint i;
    jsval elem, pushVal;

    for (i = 0; i < jss->stackDepth; i++) {
        if (!JS_GetElement(cx, jss->stack, (jsint)i, &elem))
            return JS_FALSE;
        if (JSVAL_IS_OBJECT(elem) && elem != JSVAL_NULL &&
            JSVAL_TO_OBJECT(elem) == obj) {
            JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                                 JSMSG_JSON_CYCLIC_VALUE);
            return JS_FALSE;
        }
    }
    pushVal = OBJECT_TO_JSVAL(obj);
    if (!JS_SetElement(cx, jss->stack, (jsint)jss->stackDepth, &pushVal))
        return JS_FALSE;
    jss->stackDepth++;
    return JS_TRUE;
}

static void
json_stack_pop(JSONStringifier *jss)
{
    if (jss->stackDepth > 0)
        jss->stackDepth--;
}

static JSBool
json_in_replacer(JSONStringifier *jss, JSString *name, JSBool *found)
{
    JSContext *cx = jss->cx;
    jsuint length, i;
    jsval elem;

    *found = JS_FALSE;
    if (!JS_GetArrayLength(cx, jss->replacer, &length))
        return JS_FALSE;
    for (i = 0; i < length; i++) {
        if (!JS_GetElement(cx, jss->replacer, (jsint)i, &elem))
            return JS_FALSE;
        if (JSVAL_IS_STRING(elem)) {
            JSString *s = JSVAL_TO_STRING(elem);
            size_t len = JS_GetStringLength(s);
            if (len == JS_GetStringLength(name) &&
                memcmp(JS_GetStringChars(s), JS_GetStringChars(name),
                       len * sizeof(jschar)) == 0) {
                *found = JS_TRUE;
                return JS_TRUE;
            }
        }
    }
    return JS_TRUE;
}

static JSBool
json_str_prepared(JSONStringifier *jss, jsval v, size_t depth,
                  JSBool *omitted);

/*
 * Serializes one object member: optional separator and indentation, the quoted
 * property name, a colon, and the serialized value.  A member whose value
 * turns out to be undefined (or a function) once toJSON() and the replacer
 * function have run is skipped, as required by ECMA-262 5th ed.
 */
static JSBool
json_member_serialize(JSONStringifier *jss, JSObject *obj, JSBool *first,
                      jsval key, jsval val, size_t depth)
{
    JSContext *cx = jss->cx;
    JSONBuf *out = &jss->out;
    jsval prep[1];
    JSTempValueRooter tvr;
    JSBool ok, omitted;

    prep[0] = val;
    JS_PUSH_TEMP_ROOT(cx, 1, prep, &tvr);

    ok = json_prepare_value(jss, obj, key, &prep[0]);
    if (ok && !JSVAL_IS_VOID(prep[0]) &&
        !(JSVAL_IS_OBJECT(prep[0]) && prep[0] != JSVAL_NULL &&
          JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(prep[0])))) {
        if (!*first)
            ok = jsonbuf_putc(cx, out, ',');
        if (ok) {
            *first = JS_FALSE;
            ok = json_indent(jss, depth + 1);
        }
        if (ok)
            ok = json_quote(cx, out, JSVAL_TO_STRING(key));
        if (ok)
            ok = jsonbuf_putc(cx, out, ':');
        if (ok && jss->gapLength > 0)
            ok = jsonbuf_putc(cx, out, ' ');
        if (ok)
            ok = json_str_prepared(jss, prep[0], depth + 1, &omitted);
    }

    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
json_serialize_array(JSONStringifier *jss, JSObject *obj, size_t depth)
{
    JSContext *cx = jss->cx;
    JSONBuf *out = &jss->out;
    jsuint length, i;
    JSBool ok = JS_TRUE;

    if (!JS_GetArrayLength(cx, obj, &length))
        return JS_FALSE;
    if (!jsonbuf_putc(cx, out, '['))
        return JS_FALSE;

    for (i = 0; ok && i < length; i++) {
        jsval elem[1];
        JSTempValueRooter tvr;
        JSBool omitted;

        elem[0] = JSVAL_VOID;
        JS_PUSH_TEMP_ROOT(cx, 1, elem, &tvr);

        ok = JS_GetElement(cx, obj, (jsint)i, &elem[0]);
        if (ok)
            ok = json_prepare_value(jss, obj, INT_TO_JSVAL((jsint)i),
                                    &elem[0]);
        if (ok && i > 0)
            ok = jsonbuf_putc(cx, out, ',');
        if (ok)
            ok = json_indent(jss, depth + 1);
        if (ok) {
            if (JSVAL_IS_VOID(elem[0]) ||
                (JSVAL_IS_OBJECT(elem[0]) && elem[0] != JSVAL_NULL &&
                 JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(elem[0])))) {
                ok = jsonbuf_puts(cx, out, "null");
            } else {
                ok = json_str_prepared(jss, elem[0], depth + 1, &omitted);
            }
        }

        JS_POP_TEMP_ROOT(cx, &tvr);
    }

    if (ok) {
        if (length > 0)
            ok = json_indent(jss, depth);
        if (ok)
            ok = jsonbuf_putc(cx, out, ']');
    }
    return ok;
}

static JSBool
json_serialize_object(JSONStringifier *jss, JSObject *obj, size_t depth)
{
    JSContext *cx = jss->cx;
    JSONBuf *out = &jss->out;
    JSIdArray *ida;
    jsint i;
    JSBool first = JS_TRUE;
    JSBool ok = JS_TRUE;

    ida = JS_Enumerate(cx, obj);
    if (!ida)
        return JS_FALSE;

    ok = jsonbuf_putc(cx, out, '{');

    for (i = 0; ok && i < ida->length; i++) {
        jsval keyVal, val[1];
        JSString *keyStr;
        JSTempValueRooter tvrKey, tvrVal;
        JSBool inReplacer;

        if (!JS_IdToValue(cx, ida->vector[i], &keyVal)) {
            ok = JS_FALSE;
            break;
        }
        if (!JSVAL_IS_STRING(keyVal))
            continue;
        keyStr = JSVAL_TO_STRING(keyVal);

        if (jss->replacer) {
            inReplacer = JS_FALSE;
            if (!json_in_replacer(jss, keyStr, &inReplacer)) {
                ok = JS_FALSE;
                break;
            }
            if (!inReplacer)
                continue;
        }

        JS_PUSH_TEMP_ROOT_STRING(cx, keyStr, &tvrKey);
        val[0] = JSVAL_VOID;
        JS_PUSH_TEMP_ROOT(cx, 1, val, &tvrVal);

        ok = JS_GetUCProperty(cx, obj, JS_GetStringChars(keyStr),
                              JS_GetStringLength(keyStr), &val[0]);
        if (ok)
            ok = json_member_serialize(jss, obj, &first, keyVal, val[0],
                                       depth);

        JS_POP_TEMP_ROOT(cx, &tvrVal);
        JS_POP_TEMP_ROOT(cx, &tvrKey);
    }

    if (ok) {
        if (!first)
            ok = json_indent(jss, depth);
        if (ok)
            ok = jsonbuf_putc(cx, out, '}');
    }

    JS_DestroyIdArray(cx, ida);
    return ok;
}

/*
 * Serializes a value that has already been through toJSON() and the replacer
 * function.  Number/String/Boolean wrapper objects are unwrapped here.
 */
static JSBool
json_str_prepared(JSONStringifier *jss, jsval v, size_t depth, JSBool *omitted)
{
    JSContext *cx = jss->cx;
    JSObject *obj;
    JSBool ok, b;
    jsdouble d;
    JSString *s;

    *omitted = JS_FALSE;

    if (JSVAL_IS_VOID(v)) {
        *omitted = JS_TRUE;
        return JS_TRUE;
    }
    if (JSVAL_IS_NULL(v))
        return jsonbuf_puts(cx, &jss->out, "null");
    if (JSVAL_IS_BOOLEAN(v))
        return jsonbuf_puts(cx, &jss->out, (v == JSVAL_TRUE) ? "true" : "false");
    if (JSVAL_IS_NUMBER(v)) {
        if (!JS_ValueToNumber(cx, v, &d))
            return JS_FALSE;
        return json_quote_number(cx, &jss->out, d);
    }
    if (JSVAL_IS_STRING(v))
        return json_quote(cx, &jss->out, JSVAL_TO_STRING(v));

    if (!JSVAL_IS_OBJECT(v)) {
        *omitted = JS_TRUE;
        return JS_TRUE;
    }

    obj = JSVAL_TO_OBJECT(v);
    if (JS_ObjectIsFunction(cx, obj)) {
        *omitted = JS_TRUE;
        return JS_TRUE;
    }

    /* Unwrap Number/String/Boolean objects (ECMA-262 5th ed. 15.12.3). */
    if (OBJ_GET_CLASS(cx, obj) == &js_NumberClass) {
        if (!JS_ValueToNumber(cx, v, &d))
            return JS_FALSE;
        return json_quote_number(cx, &jss->out, d);
    }
    if (OBJ_GET_CLASS(cx, obj) == &js_StringClass) {
        s = JS_ValueToString(cx, v);
        if (!s)
            return JS_FALSE;
        return json_quote(cx, &jss->out, s);
    }
    if (OBJ_GET_CLASS(cx, obj) == &js_BooleanClass) {
        jsval pv = OBJ_GET_SLOT(cx, obj, JSSLOT_PRIVATE);
        b = JSVAL_IS_BOOLEAN(pv) && JSVAL_TO_BOOLEAN(pv);
        return jsonbuf_puts(cx, &jss->out, b ? "true" : "false");
    }

    if (!json_check_depth(cx, depth))
        return JS_FALSE;
    if (!json_stack_push(jss, obj))
        return JS_FALSE;
    if (JS_IsArrayObject(cx, obj))
        ok = json_serialize_array(jss, obj, depth);
    else
        ok = json_serialize_object(jss, obj, depth);
    json_stack_pop(jss);
    return ok;
}

static JSBool
json_stringify(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    JSONStringifier jss;
    JSTempValueRooter tvrStack, tvrVal, tvrWrapper;
    jsval val[1];
    JSBool ok, omitted;
    JSString *str, *emptyKey;
    JSObject *wrapper;

    jss.cx = cx;
    jss.replacer = NULL;
    jss.replacerFn = JSVAL_VOID;
    jss.gap = NULL;
    jss.gapLength = 0;
    jss.stack = NULL;
    jss.stackDepth = 0;
    jss.out.chars = NULL;
    jss.out.length = 0;
    jss.out.capacity = 0;

    if (argc >= 2 && JSVAL_IS_OBJECT(argv[1]) && argv[1] != JSVAL_NULL) {
        JSObject *rep = JSVAL_TO_OBJECT(argv[1]);
        if (JS_IsArrayObject(cx, rep)) {
            jss.replacer = rep;
        } else if (JS_ObjectIsFunction(cx, rep)) {
            jss.replacerFn = argv[1];
        }
    }

    if (argc >= 3) {
        jsval space = argv[2];
        if (JSVAL_IS_NUMBER(space)) {
            jsdouble d;
            jsint n, i;
            if (!JS_ValueToNumber(cx, space, &d))
                return JS_FALSE;
            n = (jsint)d;
            if (n > 10)
                n = 10;
            if (n > 0) {
                jss.gap = (jschar *) JS_malloc(cx, (size_t)n * sizeof(jschar));
                if (!jss.gap) {
                    JS_ReportOutOfMemory(cx);
                    return JS_FALSE;
                }
                for (i = 0; i < n; i++)
                    jss.gap[i] = ' ';
                jss.gapLength = (size_t)n;
            }
        } else if (JSVAL_IS_STRING(space)) {
            JSString *sp = JSVAL_TO_STRING(space);
            size_t len = JS_GetStringLength(sp);
            if (len > 10)
                len = 10;
            if (len > 0) {
                jss.gap = (jschar *) JS_malloc(cx, len * sizeof(jschar));
                if (!jss.gap) {
                    JS_ReportOutOfMemory(cx);
                    return JS_FALSE;
                }
                memcpy(jss.gap, JS_GetStringChars(sp), len * sizeof(jschar));
                jss.gapLength = len;
            }
        }
    }

    jss.stack = JS_NewArrayObject(cx, 0, NULL);
    if (!jss.stack)
        goto error;

    JS_PUSH_TEMP_ROOT_OBJECT(cx, jss.stack, &tvrStack);

    val[0] = (argc >= 1) ? argv[0] : JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 1, val, &tvrVal);

    /*
     * ECMA-262 5th ed. 15.12.3: the root value is serialized as
     * Str("", {"": value}), so the replacer function gets a holder object.
     */
    ok = JS_FALSE;
    omitted = JS_FALSE;
    wrapper = JS_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (wrapper) {
        JS_PUSH_TEMP_ROOT_OBJECT(cx, wrapper, &tvrWrapper);
        emptyKey = JS_NewUCStringCopyN(cx, json_empty_chars, 0);
        if (emptyKey &&
            JS_DefineUCProperty(cx, wrapper, json_empty_chars, 0, val[0],
                                NULL, NULL, JSPROP_ENUMERATE) &&
            json_prepare_value(&jss, wrapper, STRING_TO_JSVAL(emptyKey),
                               &val[0])) {
            if (JSVAL_IS_VOID(val[0]) ||
                (JSVAL_IS_OBJECT(val[0]) && val[0] != JSVAL_NULL &&
                 JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(val[0])))) {
                omitted = JS_TRUE;
                ok = JS_TRUE;
            } else {
                ok = json_str_prepared(&jss, val[0], 0, &omitted);
            }
        }
        JS_POP_TEMP_ROOT(cx, &tvrWrapper);
    }

    JS_POP_TEMP_ROOT(cx, &tvrVal);
    JS_POP_TEMP_ROOT(cx, &tvrStack);

    if (!ok)
        goto error;

    if (omitted) {
        *rval = JSVAL_VOID;
    } else {
        str = JS_NewUCStringCopyN(cx,
                                  jss.out.chars ? jss.out.chars
                                                : json_empty_chars,
                                  jss.out.length);
        if (!str)
            goto error;
        *rval = STRING_TO_JSVAL(str);
    }
    JS_free(cx, jss.gap);
    JS_free(cx, jss.out.chars);
    return JS_TRUE;

  error:
    JS_free(cx, jss.gap);
    JS_free(cx, jss.out.chars);
    return JS_FALSE;
}

static JSFunctionSpec json_static_methods[] = {
    {"parse",     json_parse,     2, 0, 0},
    {"stringify", json_stringify, 3, 0, 0},
    {0, 0, 0, 0, 0}
};

JSClass js_JSONClass = {
    js_JSON_str,
    JSCLASS_HAS_CACHED_PROTO(JSProto_JSON),
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   JS_FinalizeStub,
    JSCLASS_NO_OPTIONAL_MEMBERS
};

JSObject *
js_InitJSONClass(JSContext *cx, JSObject *obj)
{
    JSObject *JSON;

    JSON = JS_DefineObject(cx, obj, js_JSON_str, &js_JSONClass, NULL,
                           JSPROP_READONLY | JSPROP_PERMANENT);
    if (!JSON)
        return NULL;
    if (!JS_DefineFunctions(cx, JSON, json_static_methods))
        return NULL;
    return JSON;
}






