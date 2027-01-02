/* Web fonts (@font-face) for the GDI font code.
 *
 * GDI knows fonts by the family name inside the file, so every downloaded
 * font is renamed to "rzwfN" before it is registered, and the style system
 * puts that name in place of the one the page uses.  Pages cannot see each
 * other's fonts that way, as the name is only substituted in documents that
 * declare the same URL.
 */

#include <windows.h>
#include <stdlib.h>

#include "nsRZWebFonts.h"
#include "rzSFNT.h"
#include "rzWOFF.h"

#include "nsCOMPtr.h"
#include "nsCSSStyleSheet.h"
#include "nsContentUtils.h"
#include "nsFont.h"
#include "nsIDocument.h"
#include "nsIHttpChannel.h"
#include "nsIPresShell.h"
#include "nsIScriptSecurityManager.h"
#include "nsIStreamLoader.h"
#include "nsIWeakReference.h"
#include "nsNetUtil.h"
#include "nsPresContext.h"
#include "nsPrintfCString.h"
#include "nsReadableUtils.h"
#include "nsUnicharUtils.h"
#include "nsVoidArray.h"

#define RZ_MAX_FONTS 64                  // registered per session
#define RZ_MAX_FONT_BYTES (16 * 1024 * 1024)
#define RZ_MAX_FACES_PER_FAMILY 6        // unicode-range subsets

enum RZFontState { eLoading, eReady, eFailed };

// A font file, by URL.  Kept until shutdown.
struct RZWebFont {
  nsCString    mURL;
  nsCString    mName;        // family name given to GDI
  RZFontState  mState;
  nsVoidArray  mWaiting;     // of nsIWeakReference* to pres shells
  HANDLE       mHandle;      // from AddFontMemResourceEx
  nsCString    mTempFile;    // Windows 9x
};

PRBool nsRZWebFonts::sHasFaces = PR_FALSE;

static nsVoidArray* sFonts = nsnull;   // of RZWebFont*
static PRInt32 sRegistered = 0;

typedef HANDLE (WINAPI* RZAddMemFont)(PVOID, DWORD, PVOID, DWORD*);
typedef BOOL (WINAPI* RZRemoveMemFont)(HANDLE);

static PRBool
Register(RZWebFont* aFont, unsigned char* aData, size_t aLength)
{
  HMODULE gdi = ::GetModuleHandleA("gdi32.dll");
  RZAddMemFont addMem = gdi
    ? (RZAddMemFont)::GetProcAddress(gdi, "AddFontMemResourceEx") : nsnull;
  if (addMem) {   // Windows 2000 and later: private to this process
    DWORD count = 0;
    aFont->mHandle = addMem(aData, (DWORD)aLength, nsnull, &count);
    return aFont->mHandle != nsnull;
  }

  // Windows 9x only registers files, which all programs then see.
  char dir[MAX_PATH];
  DWORD n = ::GetTempPathA(sizeof(dir), dir);
  if (!n || n >= sizeof(dir))
    return PR_FALSE;
  char path[MAX_PATH];
  if (!::GetTempFileNameA(dir, "rzf", 0, path))
    return PR_FALSE;
  aFont->mTempFile.Assign(path);
  HANDLE file = ::CreateFileA(path, GENERIC_WRITE, 0, nsnull, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_TEMPORARY, nsnull);
  if (file == INVALID_HANDLE_VALUE)
    return PR_FALSE;
  DWORD written = 0;
  BOOL ok = ::WriteFile(file, aData, (DWORD)aLength, &written, nsnull) &&
            written == (DWORD)aLength;
  ::CloseHandle(file);
  if (ok && ::AddFontResourceA(path))
    return PR_TRUE;
  ::DeleteFileA(path);
  aFont->mTempFile.Truncate();
  return PR_FALSE;
}

// Unpacks, renames and registers a downloaded file.
static PRBool
Install(RZWebFont* aFont, const PRUint8* aData, PRUint32 aLength)
{
  if (aLength < 12 || aLength > RZ_MAX_FONT_BYTES ||
      sRegistered >= RZ_MAX_FONTS)
    return PR_FALSE;

  unsigned char* unpacked = nsnull;
  size_t unpackedLength = 0;
  if (aData[0] == 'w' && aData[1] == 'O' && aData[2] == 'F' &&
      aData[3] == 'F') {
    if (!RZDecodeWOFF(aData, aLength, &unpacked, &unpackedLength))
      return PR_FALSE;
    aData = unpacked;
    aLength = (PRUint32)unpackedLength;
  }

  unsigned char* renamed = nsnull;
  size_t renamedLength = 0;
  PRBool ok = RZRenameSFNT(aData, aLength, aFont->mName.get(),
                           &renamed, &renamedLength) != 0;
  if (ok) {
    ok = Register(aFont, renamed, renamedLength);
    if (ok)
      ++sRegistered;
    free(renamed);   // GDI keeps its own copy
  }
  if (unpacked)
    free(unpacked);
  return ok;
}

// Restyles the pages that asked for the font while it was loading.
static void
Notify(RZWebFont* aFont)
{
  nsVoidArray waiting;
  waiting = aFont->mWaiting;
  aFont->mWaiting.Clear();
  for (PRInt32 i = 0; i < waiting.Count(); ++i) {
    nsIWeakReference* weak =
      NS_STATIC_CAST(nsIWeakReference*, waiting.ElementAt(i));
    nsCOMPtr<nsIPresShell> shell = do_QueryReferent(weak);
    if (shell) {
      nsPresContext* presContext = shell->GetPresContext();
      if (presContext)
        presContext->ClearStyleDataAndReflow();
    }
    NS_RELEASE(weak);
  }
}

class RZFontObserver : public nsIStreamLoaderObserver
{
public:
  RZFontObserver(RZWebFont* aFont) : mFont(aFont) {}
  virtual ~RZFontObserver() {}

  NS_DECL_ISUPPORTS
  NS_DECL_NSISTREAMLOADEROBSERVER

private:
  RZWebFont* mFont;
};

NS_IMPL_ISUPPORTS1(RZFontObserver, nsIStreamLoaderObserver)

NS_IMETHODIMP
RZFontObserver::OnStreamComplete(nsIStreamLoader* aLoader,
                                 nsISupports* aContext, nsresult aStatus,
                                 PRUint32 aLength, const PRUint8* aData)
{
  if (!sFonts)
    return NS_OK;
  PRBool ok = NS_SUCCEEDED(aStatus) && aData;
  if (ok) {
    nsCOMPtr<nsIRequest> request;
    aLoader->GetRequest(getter_AddRefs(request));
    nsCOMPtr<nsIHttpChannel> http = do_QueryInterface(request);
    if (http) {
      PRBool succeeded = PR_FALSE;
      if (NS_FAILED(http->GetRequestSucceeded(&succeeded)) || !succeeded)
        ok = PR_FALSE;
    }
  }
  mFont->mState = ok && Install(mFont, aData, aLength) ? eReady : eFailed;
  // Also after a failure: the next URL of the rule gets its turn.
  Notify(mFont);
  return NS_OK;
}

static RZWebFont*
Lookup(const nsCString& aURL)
{
  for (PRInt32 i = 0; sFonts && i < sFonts->Count(); ++i) {
    RZWebFont* font = NS_STATIC_CAST(RZWebFont*, sFonts->ElementAt(i));
    if (font->mURL.Equals(aURL))
      return font;
  }
  return nsnull;
}

static RZWebFont*
Start(const nsCString& aURL, nsIDocument* aDocument)
{
  static PRInt32 sSerial = 0;
  if (!sFonts) {
    sFonts = new nsVoidArray();
    if (!sFonts)
      return nsnull;
  }
  RZWebFont* font = new RZWebFont;
  if (!font)
    return nsnull;
  font->mURL = aURL;
  font->mName = nsPrintfCString(16, "rzwf%d", ++sSerial);
  font->mState = eLoading;
  font->mHandle = nsnull;
  sFonts->AppendElement(font);

  nsCOMPtr<nsIURI> uri;
  nsresult rv = NS_NewURI(getter_AddRefs(uri), aURL);
  nsIScriptSecurityManager* security = nsContentUtils::GetSecurityManager();
  if (NS_SUCCEEDED(rv)) {
    // a web page must not get at local files this way
    rv = security
      ? security->CheckLoadURI(aDocument->GetDocumentURI(), uri,
                               nsIScriptSecurityManager::DISALLOW_SCRIPT)
      : NS_ERROR_FAILURE;
  }
  if (NS_SUCCEEDED(rv)) {
    nsCOMPtr<RZFontObserver> observer = new RZFontObserver(font);
    // Not in the document's load group: leaving the page must not cancel a
    // font that other pages may be waiting for.
    nsCOMPtr<nsIStreamLoader> loader;
    rv = observer
      ? NS_NewStreamLoader(getter_AddRefs(loader), uri, observer, nsnull,
                           nsnull, nsnull, nsIRequest::LOAD_NORMAL,
                           aDocument->GetDocumentURI())
      : NS_ERROR_OUT_OF_MEMORY;
  }
  if (NS_FAILED(rv))
    font->mState = eFailed;
  return font;
}

static void
Wait(RZWebFont* aFont, nsPresContext* aPresContext)
{
  nsCOMPtr<nsIWeakReference> weak =
    do_GetWeakReference(aPresContext->PresShell());
  if (!weak)
    return;
  for (PRInt32 i = 0; i < aFont->mWaiting.Count(); ++i) {
    if (aFont->mWaiting.ElementAt(i) == NS_STATIC_CAST(nsIWeakReference*, weak))
      return;
  }
  nsIWeakReference* raw = weak;
  NS_ADDREF(raw);
  aFont->mWaiting.AppendElement(raw);
}

// Collects the rules for a family from a sheet and the sheets it imports.
static void
FindFaces(nsICSSStyleSheet* aSheet, nsPresContext* aPresContext,
          const nsAString& aFamily, nsVoidArray& aFaces)
{
  PRBool applicable = PR_FALSE;
  aSheet->GetApplicable(applicable);
  if (!applicable || !aSheet->UseForMedium(aPresContext))
    return;

  PRInt32 count = 0, i;
  aSheet->StyleSheetCount(count);
  for (i = 0; i < count; ++i) {
    nsCOMPtr<nsICSSStyleSheet> child;
    aSheet->GetStyleSheetAt(i, *getter_AddRefs(child));
    if (child)
      FindFaces(child, aPresContext, aFamily, aFaces);
  }

  const nsVoidArray* faces =
    NS_STATIC_CAST(nsCSSStyleSheet*, aSheet)->RZFontFaces();
  for (i = 0; faces && i < faces->Count(); ++i) {
    RZFontFace* face = NS_STATIC_CAST(RZFontFace*, faces->ElementAt(i));
    if (face->mRegular &&
        face->mFamily.Equals(aFamily, nsCaseInsensitiveStringComparator())) {
      // subsets with Latin letters come first
      if (face->mLatin)
        aFaces.InsertElementAt(face, 0);
      else
        aFaces.AppendElement(face);
    }
  }
}

struct RZApply {
  nsPresContext* presContext;
  nsIDocument*   document;
  nsString       result;
  PRBool         changed;
};

static void
AppendFamily(nsString& aList, const nsAString& aName)
{
  if (!aList.IsEmpty())
    aList.Append(PRUnichar(','));
  aList.Append(aName);
}

PR_STATIC_CALLBACK(PRBool)
ApplyFamily(const nsString& aFamily, PRBool aGeneric, void* aData)
{
  RZApply* apply = NS_STATIC_CAST(RZApply*, aData);

  if (!aGeneric) {
    nsVoidArray faces;
    PRInt32 sheets = apply->document->GetNumberOfStyleSheets();
    PRInt32 i;
    for (i = 0; i < sheets; ++i) {
      nsCOMPtr<nsICSSStyleSheet> sheet =
        do_QueryInterface(apply->document->GetStyleSheetAt(i));
      if (sheet)
        FindFaces(sheet, apply->presContext, aFamily, faces);
    }

    PRInt32 used = 0;
    for (i = 0; i < faces.Count() && used < RZ_MAX_FACES_PER_FAMILY; ++i) {
      RZFontFace* face = NS_STATIC_CAST(RZFontFace*, faces.ElementAt(i));
      for (PRInt32 u = 0; u < face->mURLs.Count(); ++u) {
        const nsCString& url = *face->mURLs.CStringAt(u);
        RZWebFont* font = Lookup(url);
        if (!font)
          font = Start(url, apply->document);
        if (!font || font->mState == eFailed)
          continue;   // try the next one
        if (font->mState == eReady) {
          AppendFamily(apply->result, NS_ConvertASCIItoUCS2(font->mName));
          apply->changed = PR_TRUE;
          ++used;
        }
        else {
          Wait(font, apply->presContext);
        }
        break;
      }
    }
    if (used)
      return PR_TRUE;
  }

  // Not a web font, or not here yet: leave the name as it is.
  if (aGeneric || aFamily.IsEmpty() || aFamily.FindChar(' ') < 0) {
    AppendFamily(apply->result, aFamily);
  }
  else {
    nsAutoString quoted;
    quoted.Append(PRUnichar('"'));
    quoted.Append(aFamily);
    quoted.Append(PRUnichar('"'));
    AppendFamily(apply->result, quoted);
  }
  return PR_TRUE;
}

void
nsRZWebFonts::Apply(nsPresContext* aPresContext, nsString& aFamilies)
{
  if (!sHasFaces || !aPresContext->PresShell() ||
      !nsContentUtils::GetBoolPref("gfx.downloadable_fonts.enabled", PR_TRUE))
    return;

  RZApply apply;
  apply.presContext = aPresContext;
  apply.document = aPresContext->PresShell()->GetDocument();
  apply.changed = PR_FALSE;
  if (!apply.document)
    return;

  nsFont font(aFamilies, 0, 0, 0, 0, 0);
  font.EnumerateFamilies(ApplyFamily, &apply);
  if (apply.changed)
    aFamilies = apply.result;
}

void
nsRZWebFonts::Shutdown()
{
  if (!sFonts)
    return;
  HMODULE gdi = ::GetModuleHandleA("gdi32.dll");
  RZRemoveMemFont removeMem = gdi
    ? (RZRemoveMemFont)::GetProcAddress(gdi, "RemoveFontMemResourceEx")
    : nsnull;
  for (PRInt32 i = 0; i < sFonts->Count(); ++i) {
    RZWebFont* font = NS_STATIC_CAST(RZWebFont*, sFonts->ElementAt(i));
    if (font->mHandle && removeMem)
      removeMem(font->mHandle);
    if (!font->mTempFile.IsEmpty()) {
      ::RemoveFontResourceA(font->mTempFile.get());
      ::DeleteFileA(font->mTempFile.get());
    }
    for (PRInt32 w = 0; w < font->mWaiting.Count(); ++w) {
      nsIWeakReference* weak =
        NS_STATIC_CAST(nsIWeakReference*, font->mWaiting.ElementAt(w));
      NS_RELEASE(weak);
    }
    delete font;
  }
  delete sFonts;
  sFonts = nsnull;
}
