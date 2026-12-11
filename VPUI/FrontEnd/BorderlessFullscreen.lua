-------------------------------------------------
-- Borderless fullscreen
-------------------------------------------------
-- Fullscreen is windowed mode at the screen's resolution, which the Community Patch DLL turns into a window
-- without a title bar and edges (CvWindowWatch.cpp): it looks like the game's own fullscreen, but Alt+Tab, the
-- taskbar and minimizing work at once. A window of a smaller size gets its title bar back from the DLL. Only when
-- the Community Patch is loaded with the game (a modpack): through the Mods menu its DLL comes later, and the menus
-- would show a window with a title bar until then.
-- Included by VPUI's FrontEnd.lua (which is also used with EUI) and by the OptionsMenu.lua of VPUI and of EUI (UI_bc1):
-- every install with EUI has VPUI too.

local COMMUNITY_PATCH_ID = "d1b6328c-ff44-4b0d-aad7-c657f83610cd";
local bAvailable;
local fCheckWait; -- seconds to the next check, nil when there is nothing to check
local iApplies = 0;
local bLeftOwnFullscreen = false; -- the game's own fullscreen was just left: borderless comes next

BorderlessFullscreen = {};

function BorderlessFullscreen.IsAvailable()
	if bAvailable == nil then
		-- The Community Patch's database, not through the Mods menu
		bAvailable = GameInfo.CustomModOptions ~= nil;
		for _, kMod in ipairs(Modding.GetActivatedMods()) do
			if kMod.ID == COMMUNITY_PATCH_ID then
				bAvailable = false;
			end
		end
	end
	return bAvailable;
end

-- Fullscreen as the options show it: windowed at the screen's resolution, or the game's own fullscreen (which
-- BorderlessFullscreen.Step turns into windowed)
function BorderlessFullscreen.IsChosen()
	local iWidth, iHeight = OptionsManager.GetMaxResolution();
	local iWindowX, iWindowY = OptionsManager.GetWindowResolution_Cached();
	return OptionsManager.GetFullscreen_Cached() or (iWindowX == iWidth and iWindowY == iHeight);
end

function BorderlessFullscreen.Choose()
	local iWidth, iHeight = OptionsManager.GetMaxResolution();
	OptionsManager.SetFullscreen_Cached(false);
	OptionsManager.SetWindowResolution_Cached(iWidth, iHeight);
end

-- Applying a resolution makes the game draw at its window's size, so it is applied again after the DLL changed
-- the window: when the game is in its own fullscreen, draws at another size than the screen's in borderless
-- fullscreen, or in a window draws at the whole window's size (as for a window without a title bar)
function BorderlessFullscreen.NeedsApply()
	local iDrawX, iDrawY = UIManager:GetScreenSizeVal();
	if OptionsManager.GetFullscreen_Cached() then
		return true;
	elseif BorderlessFullscreen.IsChosen() then
		local iWidth, iHeight = OptionsManager.GetMaxResolution();
		return iDrawX ~= iWidth or iDrawY ~= iHeight;
	end
	local iWindowX, iWindowY = OptionsManager.GetWindowResolution_Cached();
	return iDrawX == iWindowX and iDrawY == iWindowY;
end

-- After the game starts or a resolution is applied: check after a second (the DLL has changed the window by
-- then), and again after each re-apply, at most four times
function BorderlessFullscreen.StartCheck()
	if BorderlessFullscreen.IsAvailable() then
		fCheckWait = 1;
		iApplies = 0;
		bLeftOwnFullscreen = false;
	end
end

-- From a context's update function; true while checks are left
function BorderlessFullscreen.Step( fDTime )
	if not fCheckWait then
		return false;
	end
	fCheckWait = fCheckWait - fDTime;
	if fCheckWait > 0 then
		return true;
	end
	if iApplies < 4 and (bLeftOwnFullscreen or BorderlessFullscreen.NeedsApply()) then
		iApplies = iApplies + 1;
		if OptionsManager.GetFullscreen_Cached() then
			-- The game's own fullscreen may run at a lower resolution than the screen's, and while it runs that is
			-- the screen's resolution: leave it first, and choose borderless at the screen's own resolution next
			OptionsManager.SetFullscreen_Cached(false);
			bLeftOwnFullscreen = true;
		elseif bLeftOwnFullscreen then
			BorderlessFullscreen.Choose();
			bLeftOwnFullscreen = false;
		end
		OptionsManager.CommitResolutionOptions();
		fCheckWait = 2;
		return true;
	end
	fCheckWait = nil;
	return false;
end

-- A context's update function while checks are left
local function CheckOnUpdate( fDTime )
	if not BorderlessFullscreen.Step(fDTime) then
		ContextPtr:ClearUpdate();
	end
end

-- Give the context's update to the checks until they are done; clear it when none are left
function BorderlessFullscreen.KeepChecking()
	if BorderlessFullscreen.Step(0) then
		ContextPtr:SetUpdate(CheckOnUpdate);
	else
		ContextPtr:ClearUpdate();
	end
end

-- When the game starts (FrontEnd.lua): turn the game's own fullscreen into borderless fullscreen, and apply the
-- resolution again once the DLL has changed the window
function BorderlessFullscreen.CheckAtStart()
	if BorderlessFullscreen.IsAvailable() then
		OptionsManager.SyncResolutionOptionsCache();
		BorderlessFullscreen.StartCheck();
		BorderlessFullscreen.KeepChecking();
	end
end

-- The Options screen (OptionsMenu.lua): Fullscreen ticked is borderless fullscreen, at the screen's resolution
-- (shown, not changeable); unticked is a window of the size chosen in the window resolution pulldown
function BorderlessFullscreen.ShowInOptions()
	if not BorderlessFullscreen.IsAvailable() then
		return;
	end
	local bBorderless = BorderlessFullscreen.IsChosen();
	local iWidth, iHeight;
	if bBorderless then
		iWidth, iHeight = OptionsManager.GetMaxResolution();
	else
		iWidth, iHeight = OptionsManager.GetWindowResolution_Cached();
	end
	Controls.FullscreenCheck:SetCheck(bBorderless);
	Controls.FSResolutionPull:SetHide(true);
	Controls.WResolutionPull:SetHide(false);
	Controls.WResolutionPull:SetDisabled(bBorderless);
	Controls.WResolutionPull:GetButton():SetText(iWidth .. "x" .. iHeight);
end

-- The Options screen's Fullscreen check box: borderless fullscreen, or a window of the largest size in
-- tWindowSizes ({x=, y=}, largest first) that leaves room for its title bar and the taskbar (or three quarters of
-- the screen when none does). False when the check box keeps the game's meaning
function BorderlessFullscreen.HandleFullscreenToggle( bIsChecked, tWindowSizes )
	if not BorderlessFullscreen.IsAvailable() then
		return false;
	end
	if bIsChecked then
		BorderlessFullscreen.Choose();
	else
		OptionsManager.SetFullscreen_Cached(false);
		local iWidth, iHeight = OptionsManager.GetMaxResolution();
		local iX, iY = math.floor(iWidth * 3 / 4), math.floor(iHeight * 3 / 4); -- when no listed size fits
		for _, kSize in ipairs(tWindowSizes) do
			if kSize.x < iWidth and kSize.y <= iHeight - 120 then
				iX, iY = kSize.x, kSize.y;
				break;
			end
		end
		OptionsManager.SetWindowResolution_Cached(iX, iY);
	end
	BorderlessFullscreen.ShowInOptions();
	return true;
end
