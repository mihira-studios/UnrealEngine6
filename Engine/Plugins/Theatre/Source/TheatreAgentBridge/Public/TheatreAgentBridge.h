// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "HttpRouteHandle.h"
#include "Modules/ModuleManager.h"

class IHttpRouter;

/**
 * TheatreAgentBridge — exposes a localhost HTTP endpoint that an external
 * agent host can use to dispatch commands into theatre_dispatch. All work
 * is marshalled onto the UE game thread because Python and the USD stage
 * actor are not thread-safe.
 *
 * The module hosts:
 *   POST /exec    -> {"cmd":"...", "args":[...], "kwargs":{...}}
 *                    forwards to theatre_dispatch and returns its JSON result.
 *                    Requires the X-Theatre-Bridge-Token header to match the
 *                    single-line token file <UserSettingsDir>/Theatre/.bridge_token,
 *                    minted automatically on startup when the current user has a
 *                    remembered MVL launcher login (see EnsureBridgeToken)
 *                    (401 otherwise; all calls rejected if the file is absent).
 *   GET  /healthz -> liveness probe ({"ok": true}).
 *
 * Both routes reject any request whose peer address is not loopback (403);
 * the bridge is strictly on-box regardless of the engine's listener config.
 */
class FTheatreAgentBridgeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void StartHttpServer();
	void StopHttpServer();

	uint32 BoundPort = 0;
	TSharedPtr<IHttpRouter> Router;
	FHttpRouteHandle ExecRouteHandle;
	FHttpRouteHandle HealthRouteHandle;
};
