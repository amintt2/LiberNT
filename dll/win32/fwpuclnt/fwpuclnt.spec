@ stdcall FwpmCalloutAdd0(ptr ptr ptr ptr)
@ stdcall FwpmCalloutCreateEnumHandle0(ptr ptr ptr)
@ stdcall FwpmCalloutDeleteById0(ptr long)
@ stdcall FwpmCalloutDeleteByKey0(ptr ptr)
@ stdcall FwpmCalloutDestroyEnumHandle0(ptr ptr)
@ stdcall FwpmCalloutEnum0(ptr ptr long ptr ptr)
@ stdcall FwpmCalloutGetById0(ptr long ptr)
@ stdcall FwpmCalloutGetByKey0(ptr ptr ptr)
@ stub FwpmCalloutGetSecurityInfoByKey0
@ stub FwpmCalloutSetSecurityInfoByKey0
@ stdcall FwpmCalloutSubscribeChanges0(ptr ptr ptr ptr ptr)
@ stub FwpmCalloutSubscriptionsGet0
@ stdcall FwpmCalloutUnsubscribeChanges0(ptr ptr)
@ stub FwpmDiagnoseNetFailure0
@ stdcall FwpmEngineClose0(ptr)
@ stub FwpmEngineGetOption0
@ stub FwpmEngineGetSecurityInfo0
@ stdcall FwpmEngineOpen0(wstr long ptr ptr ptr)
@ stub FwpmEngineSetOption0
@ stub FwpmEngineSetSecurityInfo0
@ stub FwpmEventProviderCreate0
@ stub FwpmEventProviderDestroy0
@ stub FwpmEventProviderFireNetEvent0
@ stub FwpmEventProviderIsNetEventTypeEnabled0
@ stdcall FwpmFilterAdd0(ptr ptr ptr ptr)
@ stdcall FwpmFilterCreateEnumHandle0(ptr ptr ptr)
@ stdcall FwpmFilterDeleteById0(ptr int64)
@ stdcall FwpmFilterDeleteByKey0(ptr ptr)
@ stdcall FwpmFilterDestroyEnumHandle0(ptr ptr)
@ stdcall FwpmFilterEnum0(ptr ptr long ptr ptr)
@ stdcall FwpmFilterGetById0(ptr int64 ptr)
@ stdcall FwpmFilterGetByKey0(ptr ptr ptr)
@ stub FwpmFilterGetSecurityInfoByKey0
@ stub FwpmFilterSetSecurityInfoByKey0
@ stub FwpmFilterSubscribeChanges0
@ stub FwpmFilterSubscriptionsGet0
@ stub FwpmFilterUnsubscribeChanges0
@ stdcall FwpmFreeMemory0(ptr)
@ stdcall FwpmGetAppIdFromFileName0(wstr ptr)
@ stub FwpmIPsecTunnelAdd0
@ stub FwpmIPsecTunnelDeleteByKey0
@ stub FwpmLayerCreateEnumHandle0
@ stub FwpmLayerDestroyEnumHandle0
@ stub FwpmLayerEnum0
@ stub FwpmLayerGetById0
@ stub FwpmLayerGetByKey0
@ stub FwpmLayerGetSecurityInfoByKey0
@ stub FwpmLayerSetSecurityInfoByKey0
@ stub FwpmNetEventCreateEnumHandle0
@ stub FwpmNetEventDestroyEnumHandle0
@ stub FwpmNetEventEnum0
@ stub FwpmNetEventsGetSecurityInfo0
@ stub FwpmNetEventsSetSecurityInfo0
@ stdcall FwpmProviderAdd0(ptr ptr ptr)
@ stdcall FwpmProviderContextAdd0(ptr ptr ptr ptr)
@ stdcall FwpmProviderContextCreateEnumHandle0(ptr ptr ptr)
@ stdcall FwpmProviderContextDeleteById0(ptr int64)
@ stdcall FwpmProviderContextDeleteByKey0(ptr ptr)
@ stdcall FwpmProviderContextDestroyEnumHandle0(ptr ptr)
@ stdcall FwpmProviderContextEnum0(ptr ptr long ptr ptr)
@ stdcall FwpmProviderContextEnum1(ptr ptr long ptr ptr)
@ stdcall FwpmProviderContextEnum2(ptr ptr long ptr ptr)
@ stdcall FwpmProviderContextEnum3(ptr ptr long ptr ptr)
@ stdcall FwpmProviderContextGetById0(ptr int64 ptr)
@ stdcall FwpmProviderContextGetById1(ptr int64 ptr)
@ stdcall FwpmProviderContextGetById2(ptr int64 ptr)
@ stdcall FwpmProviderContextGetById3(ptr int64 ptr)
@ stdcall FwpmProviderContextGetByKey0(ptr ptr ptr)
@ stub FwpmProviderContextGetSecurityInfoByKey0
@ stub FwpmProviderContextSetSecurityInfoByKey0
@ stub FwpmProviderContextSubscribeChanges0
@ stub FwpmProviderContextSubscriptionsGet0
@ stub FwpmProviderContextUnsubscribeChanges0
@ stdcall FwpmProviderCreateEnumHandle0(ptr ptr ptr)
@ stdcall FwpmProviderDeleteByKey0(ptr ptr)
@ stdcall FwpmProviderDestroyEnumHandle0(ptr ptr)
@ stdcall FwpmProviderEnum0(ptr ptr long ptr ptr)
@ stdcall FwpmProviderGetByKey0(ptr ptr ptr)
@ stub FwpmProviderGetSecurityInfoByKey0
@ stub FwpmProviderSetSecurityInfoByKey0
@ stub FwpmProviderSubscribeChanges0
@ stub FwpmProviderSubscriptionsGet0
@ stub FwpmProviderUnsubscribeChanges0
@ stdcall FwpmSessionCreateEnumHandle0(ptr ptr ptr)
@ stdcall FwpmSessionDestroyEnumHandle0(ptr ptr)
@ stdcall FwpmSessionEnum0(ptr ptr long ptr ptr)
@ stdcall FwpmSubLayerAdd0(ptr ptr ptr)
@ stdcall FwpmSubLayerCreateEnumHandle0(ptr ptr ptr)
@ stdcall FwpmSubLayerDeleteByKey0(ptr ptr)
@ stdcall FwpmSubLayerDestroyEnumHandle0(ptr ptr)
@ stdcall FwpmSubLayerEnum0(ptr ptr long ptr ptr)
@ stdcall FwpmSubLayerGetByKey0(ptr ptr ptr)
@ stub FwpmSubLayerGetSecurityInfoByKey0
@ stub FwpmSubLayerSetSecurityInfoByKey0
@ stub FwpmSubLayerSubscribeChanges0
@ stub FwpmSubLayerSubscriptionsGet0
@ stub FwpmSubLayerUnsubscribeChanges0
@ stub FwpmTraceRestoreDefaults0
@ stdcall FwpmTransactionAbort0(ptr)
@ stdcall FwpmTransactionBegin0(ptr long)
@ stdcall FwpmTransactionCommit0(ptr)
@ stub FwpsAleExplicitCredentialsQuery0
@ stub FwpsClassifyUser0
@ stub FwpsFreeMemory0
@ stub FwpsGetInProcReplicaOffset0
@ stub FwpsLayerCreateInProcReplica0
@ stub FwpsLayerReleaseInProcReplica0
@ stub FwpsOpenToken0
@ stub IPsecGetStatistics0
@ stub IPsecKeyModuleAdd0
@ stub IPsecKeyModuleCompleteAcquire0
@ stub IPsecKeyModuleDelete0
@ stub IPsecSaContextAddInbound0
@ stub IPsecSaContextAddOutbound0
@ stub IPsecSaContextCreate0
@ stub IPsecSaContextCreateEnumHandle0
@ stub IPsecSaContextDeleteById0
@ stub IPsecSaContextDestroyEnumHandle0
@ stub IPsecSaContextEnum0
@ stub IPsecSaContextExpire0
@ stub IPsecSaContextGetById0
@ stub IPsecSaContextGetSpi0
@ stub IPsecSaCreateEnumHandle0
@ stub IPsecSaDbGetSecurityInfo0
@ stub IPsecSaDbSetSecurityInfo0
@ stub IPsecSaDestroyEnumHandle0
@ stub IPsecSaEnum0
@ stub IPsecSaInitiateAsync0
@ stub IkeextGetConfigParameters0
@ stub IkeextGetStatistics0
@ stub IkeextSaCreateEnumHandle0
@ stub IkeextSaDbGetSecurityInfo0
@ stub IkeextSaDbSetSecurityInfo0
@ stub IkeextSaDeleteById0
@ stub IkeextSaDestroyEnumHandle0
@ stub IkeextSaEnum0
@ stub IkeextSaGetById0
@ stub IkeextSetConfigParameters0
@ stub WSADeleteSocketPeerTargetName
@ stub WSAImpersonateSocketPeer
@ stub WSAQuerySocketSecurity
@ stub WSARevertImpersonation
@ stub WSASetSocketPeerTargetName
@ stub WSASetSocketSecurity
@ stub WfpClearIpsecProposal
@ stub WfpFillIkeProposal
@ stub WfpFillIpsecProposal
@ stub WfpFilterListDestroy
@ stub WfpFilterListIpsecTransportV4Create
@ stub WfpFilterListIpsecTransportV6Create
@ stub WfpGetV4TransportSaSelectors
@ stub wfpdiagW
@ stdcall FwpmProviderContextAdd2(ptr ptr ptr ptr)
@ stdcall FwpmProviderContextAdd1(ptr ptr ptr ptr)
@ stdcall FwpmProviderContextAdd3(ptr ptr ptr ptr)
@ stdcall FwpmProviderContextGetByKey2(ptr ptr ptr)
@ stdcall FwpmProviderContextGetByKey1(ptr ptr ptr)
@ stdcall FwpmProviderContextGetByKey3(ptr ptr ptr)
