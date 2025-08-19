# Install script for directory: /home/sarah/Programming/LaminarTradingFlow/external/ibapi

# Set the install prefix
if(NOT DEFINED CMAKE_INSTALL_PREFIX)
  set(CMAKE_INSTALL_PREFIX "/usr/local")
endif()
string(REGEX REPLACE "/$" "" CMAKE_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")

# Set the install configuration name.
if(NOT DEFINED CMAKE_INSTALL_CONFIG_NAME)
  if(BUILD_TYPE)
    string(REGEX REPLACE "^[^A-Za-z0-9_]+" ""
           CMAKE_INSTALL_CONFIG_NAME "${BUILD_TYPE}")
  else()
    set(CMAKE_INSTALL_CONFIG_NAME "Release")
  endif()
  message(STATUS "Install configuration: \"${CMAKE_INSTALL_CONFIG_NAME}\"")
endif()

# Set the component getting installed.
if(NOT CMAKE_INSTALL_COMPONENT)
  if(COMPONENT)
    message(STATUS "Install component: \"${COMPONENT}\"")
    set(CMAKE_INSTALL_COMPONENT "${COMPONENT}")
  else()
    set(CMAKE_INSTALL_COMPONENT)
  endif()
endif()

# Install shared libraries without execute permission?
if(NOT DEFINED CMAKE_INSTALL_SO_NO_EXE)
  set(CMAKE_INSTALL_SO_NO_EXE "1")
endif()

# Is this installation the result of a crosscompile?
if(NOT DEFINED CMAKE_CROSSCOMPILING)
  set(CMAKE_CROSSCOMPILING "FALSE")
endif()

# Set path to fallback-tool for dependency-resolution.
if(NOT DEFINED CMAKE_OBJDUMP)
  set(CMAKE_OBJDUMP "/usr/bin/objdump")
endif()

if(CMAKE_INSTALL_COMPONENT STREQUAL "Unspecified" OR NOT CMAKE_INSTALL_COMPONENT)
  file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/lib" TYPE STATIC_LIBRARY FILES "/home/sarah/Programming/LaminarTradingFlow/build/external/ibapi/libtwsapi.a")
endif()

if(CMAKE_INSTALL_COMPONENT STREQUAL "Unspecified" OR NOT CMAKE_INSTALL_COMPONENT)
  file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/include/twsapi" TYPE FILE FILES
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/CommissionAndFeesReport.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/CommonDefs.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/Contract.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/ContractCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/Decimal.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/DefaultEWrapper.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/DepthMktDataDescription.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EClient.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EClientException.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EClientMsgSink.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EClientSocket.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EDecoder.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EMessage.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EMutex.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EOrderDecoder.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EPosixClientSocketPlatform.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EReader.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EReaderOSSignal.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EReaderSignal.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/ESocket.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/ETransport.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EWrapper.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/EWrapper_prototypes.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/Execution.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/FamilyCode.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/HistogramEntry.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/HistoricalSession.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/HistoricalTick.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/HistoricalTickBidAsk.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/HistoricalTickLast.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/IExternalizable.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/IneligibilityReason.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/MarginCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/NewsProvider.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/OperatorCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/Order.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/OrderCancel.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/OrderCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/OrderState.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/PercentChangeCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/PriceCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/PriceIncrement.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/ScannerSubscription.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/SoftDollarTier.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/StdAfx.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/TagValue.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/TickAttrib.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/TickAttribBidAsk.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/TickAttribLast.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/TimeCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/TwsSocketClientErrors.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/Utils.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/VolumeCondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/WshEventData.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/bar.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/executioncondition.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/platformspecific.h"
    "/home/sarah/Programming/LaminarTradingFlow/external/ibapi/resource.h"
    )
endif()

string(REPLACE ";" "\n" CMAKE_INSTALL_MANIFEST_CONTENT
       "${CMAKE_INSTALL_MANIFEST_FILES}")
if(CMAKE_INSTALL_LOCAL_ONLY)
  file(WRITE "/home/sarah/Programming/LaminarTradingFlow/build/external/ibapi/install_local_manifest.txt"
     "${CMAKE_INSTALL_MANIFEST_CONTENT}")
endif()
