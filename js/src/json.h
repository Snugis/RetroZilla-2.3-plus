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

#ifndef json_h___
#define json_h___

/*
 * The JSON object: JSON.parse and JSON.stringify (ECMA-262 5th edition 15.12).
 */
#include "jspubtd.h"

extern JSObject *
js_InitJSONClass(JSContext *cx, JSObject *obj);

extern JSClass js_JSONClass;

#endif /* json_h___ */
