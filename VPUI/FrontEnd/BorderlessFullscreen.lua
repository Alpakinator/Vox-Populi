-------------------------------------------------
-- Borderless fullscreen
-------------------------------------------------
-- Fullscreen is windowed mode at the screen's resolution, which the Community Patch DLL turns into a window
-- without a title bar and edges (CvWindowWatch.cpp): it looks like the game's own fullscreen, but Alt+Tab, the
-- taskbar and minimizing work at once. A window of a smaller size gets its title bar back from the DLL. The game's
-- own fullscreen stays for resolutions below the screen's (for speed, or with DirectX 9, which draws the map at most
-- 2048 pixels wide), and where Windows scales the screen (a borderless window would be stretched). Only when
-- the Community Patch is loaded with the game (a modpack): through the Mods menu its DLL comes later, and the menus
-- would show a window with a title bar until then.
-- Included by VPUI's FrontEnd.lua (which is also used with EUI) and by the OptionsMenu.lua of VPUI and of EUI (UI_bc1):
-- every install with EUI has VPUI too.

local COMMUNITY_PATCH_ID = "d1b6328c-ff44-4b0d-aad7-c657f83610cd";
local bAvailable;
local fCheckWait; -- seconds to the next check, nil when there is nothing to check
local iApplies = 0;
local iLastDrawX, iLastDrawY; -- the picture's size when the resolution was last applied again
local bChooseOnceLeft = false; -- borderless was chosen while the game's own fullscreen ran: choose it again once left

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

-- The largest fullscreen resolution the display lists
local function GetLargestResolution()
	local iBestX, iBestY = 0, 0;
	for i = 0, UIManager:GetResCount() - 1 do
		local iX, iY, _, _, _, iAdapter = UIManager:GetResInfo(i);
		if iAdapter == 0 and iX * iY > iBestX * iBestY then
			iBestX, iBestY = iX, iY;
		end
	end
	return iBestX, iBestY;
end

-- A fullscreen resolution that borderless fullscreen shows the same: the screen's own. The screen reports the
-- resolution of the game's own fullscreen while it runs, and where Windows scales the screen it reports a smaller
-- desktop than the largest resolution, so both have to match
local function IsScreenResolution( iX, iY )
	local iWidth, iHeight = OptionsManager.GetMaxResolution();
	local iLargestX, iLargestY = GetLargestResolution();
	return iX == iWidth and iY == iHeight and iX == iLargestX and iY == iLargestY;
end

-- Borderless fullscreen chosen: windowed at the screen's resolution
function BorderlessFullscreen.IsChosen()
	local iWidth, iHeight = OptionsManager.GetMaxResolution();
	local iWindowX, iWindowY = OptionsManager.GetWindowResolution_Cached();
	return not OptionsManager.GetFullscreen_Cached() and iWindowX == iWidth and iWindowY == iHeight;
end

function BorderlessFullscreen.Choose()
	local iWidth, iHeight = OptionsManager.GetMaxResolution();
	OptionsManager.SetFullscreen_Cached(false);
	OptionsManager.SetWindowResolution_Cached(iWidth, iHeight);
	-- While the game's own fullscreen runs, the screen reports its resolution, which may be lower than the screen's own
	bChooseOnceLeft = OptionsManager.GetFullscreen();
end

-- Applying a resolution makes the game draw at its window's size, so it is applied again after the DLL changed
-- the window: when the game is in its own fullscreen at the screen's resolution (it becomes borderless), draws at
-- another size than the screen's in borderless fullscreen, or in a window draws at least at the whole window's size
-- (as for a window without a title bar; inside its title bar and edges the picture is smaller)
function BorderlessFullscreen.NeedsApply()
	if OptionsManager.GetFullscreen_Cached() then
		local iX, iY = UIManager:GetResInfo(OptionsManager.GetResolution_Cached());
		return IsScreenResolution(iX, iY);
	end
	local iDrawX, iDrawY = UIManager:GetScreenSizeVal();
	if BorderlessFullscreen.IsChosen() then
		local iWidth, iHeight = OptionsManager.GetMaxResolution();
		return iDrawX ~= iWidth or iDrawY ~= iHeight;
	end
	-- Under Wine a window's picture can fill it: once applying again changed nothing, stop
	local iWindowX, iWindowY = OptionsManager.GetWindowResolution_Cached();
	return (iDrawX >= iWindowX or iDrawY >= iWindowY) and (iApplies == 0 or iDrawX ~= iLastDrawX or iDrawY ~= iLastDrawY);
end

-- After the game starts or a resolution is applied: check after a second (the DLL has changed the window by
-- then), and again after each re-apply, at most four times
function BorderlessFullscreen.StartCheck()
	if BorderlessFullscreen.IsAvailable() then
		fCheckWait = 1;
		iApplies = 0;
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
	if bChooseOnceLeft and OptionsManager.GetFullscreen_Cached() then
		bChooseOnceLeft = false; -- the game's own fullscreen again (the change was reverted)
	elseif bChooseOnceLeft and not OptionsManager.GetFullscreen() then
		BorderlessFullscreen.Choose(); -- now at the screen's own resolution
	end
	if iApplies < 4 and BorderlessFullscreen.NeedsApply() then
		iApplies = iApplies + 1;
		iLastDrawX, iLastDrawY = UIManager:GetScreenSizeVal();
		if OptionsManager.GetFullscreen_Cached() then
			BorderlessFullscreen.Choose();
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

-- The Options screen (OptionsMenu.lua): Fullscreen ticked is borderless fullscreen, shown as the screen's
-- resolution in the fullscreen resolution pulldown, or the game's own fullscreen at a resolution picked there;
-- unticked is a window of the size chosen in the window resolution pulldown
function BorderlessFullscreen.ShowInOptions()
	if not BorderlessFullscreen.IsAvailable() then
		return;
	end
	local bBorderless = BorderlessFullscreen.IsChosen();
	local bFullscreen = bBorderless or OptionsManager.GetFullscreen_Cached();
	Controls.FullscreenCheck:SetCheck(bFullscreen);
	Controls.FSResolutionPull:SetHide(not bFullscreen);
	Controls.WResolutionPull:SetHide(bFullscreen);
	if bBorderless then
		local iWidth, iHeight = OptionsManager.GetMaxResolution();
		Controls.FSResolutionPull:GetButton():SetText(iWidth .. "x" .. iHeight);
	end
	local iWindowX, iWindowY = OptionsManager.GetWindowResolution_Cached();
	Controls.WResolutionPull:GetButton():SetText(iWindowX .. "x" .. iWindowY);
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
		bChooseOnceLeft = false;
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

-- The Options screen's fullscreen resolution pulldown, after it set the resolution: the screen's own is borderless
-- fullscreen, another one the game's own fullscreen
function BorderlessFullscreen.ChooseFullscreenResolution( iWidth, iHeight )
	if not BorderlessFullscreen.IsAvailable() then
		return;
	end
	if IsScreenResolution(iWidth, iHeight) then
		BorderlessFullscreen.Choose();
	else
		bChooseOnceLeft = false;
		OptionsManager.SetFullscreen_Cached(true);
	end
	BorderlessFullscreen.ShowInOptions();
end
