#include "os/ErrorHandling.h"

#ifdef WINDOWS
#include <Windows.h>
#else
#include <string.h>
#include <errno.h>
#endif


// Qualified definitions: with "using namespace" alone these would be new global functions, and
// the ones declared in Gicame::Error would stay undefined.
int Gicame::Error::getLastCode() {
    #ifdef WINDOWS
    return WSAGetLastError();
    #else
    return errno;
    #endif
}

std::string Gicame::Error::getLastErrorAsString() {
    #ifdef WINDOWS

    char* s = NULL;
    DWORD ec = FormatMessageA(
    	FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
    	NULL, WSAGetLastError(),
    	MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
    	(LPSTR)&s, 0, NULL
    );
    if(ec <= 0) {
    	LocalFree(s);
    	return std::string("Unknown error");
    }
    const std::string errStr(s);
    LocalFree(s);
    return errStr;

    #else

    return std::string(strerror(errno));

    #endif
}
