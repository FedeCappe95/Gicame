#include "network/NetworkUtility.h"
#include <string>
#ifdef WINDOWS
#include <winsock2.h>
#endif


#ifdef WINDOWS
#pragma comment(lib, "ws2_32.lib")
#endif


// Data
#ifdef WINDOWS
static bool wsaStarted = false;
#endif


#ifdef WINDOWS
void Gicame::startWsaIfNeeded() {
	if (wsaStarted)
		return;

	WSADATA wsaData;
	int errorCode = WSAStartup(MAKEWORD(2,2), &wsaData);
	if(errorCode != 0) 
		throw RUNTIME_ERROR("WSAStartup(...) failed, result is " + std::to_string(errorCode));

	wsaStarted = true;
}
#endif
