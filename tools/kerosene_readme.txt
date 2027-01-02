开放麦 Open Mic {VERSION} · Kerosene 测试版

安装与更新

1. 完全退出游戏。找到当前启动器加载 Kerosene.asi、ViceHook.dll 和 ViceLuau.asi 的目录。
   本版适配 PC 版 1.0.2.1、Kerosene 扩展接口 1.4、ViceHook 0.40.0 和 ViceLuau。
2. 将 OpenMic.asi、festival.asi 和 OpenMicPose.asi 放入该目录，合并 plugins 和 scripts 文件夹。
   保持 plugins\vi-emotes-pose.asi 的相对位置。每个目录只装一份 Open Mic，避免与独立版 VI Emotes 混装。
3. 使用多个启动器时，每个独立的 Kerosene 目录分别安装一次。更新时保留 scripts\.data 中的成绩和设置。
   如果使用过 ViceHook 热重载，请完整重启游戏，让动作与表情组件重新加载。

选曲与演奏

自由探索时步行到紫色舞台标记附近或开阔平地。进入 Kerosene → 扩展 → Open Mic → 打开选曲，
然后关闭 Kerosene 菜单。中文 Windows 下界面为简体中文，曲名和艺人名沿用原文。

上下键选曲，左右键切换难度（含“观赏”），Q / E 切换收藏、最近演奏和电台，PgUp / PgDn 按首字母跳转。
F 收藏或取消收藏，R 随机选曲，C 打开设置，Enter 开始演奏，Delete 返回。
默认音轨键为 D、F、J、K，空格触发爆发。演出时长按 Delete 或手柄方向键下可暂停或退出。
游戏内的电台提供歌曲。选曲页无法打开时，请查看 ViceHook.log 中的 Open Mic、festival 和 ViceLuau 记录。

显示差异

演奏时，音符、长按尾巴、节拍线和命中光效按音频时钟独立刷新。切出游戏时独立绘制层会隐藏。
如果独立绘制层不可用，音符由游戏脚本绘制。ViceHook.log 的 HUD 表示脚本更新频率，notes 表示音符层提交频率。
本版用系统字体显示中文和拉丁字母，以便按分辨率缩放。原版字体随包保留。
地图上的舞台使用紫色标记，舞台交互处保留麦克风图标。选中行的心形和星星使用深色字符。

卸载

如果上次在演出中意外退出，请先装着本扩展进一次游戏以恢复音量。退出游戏后，按下方 REMOVE 列表移除文件。
保留 scripts\.data 可保留成绩和个人设置。

Open Mic {VERSION} for Kerosene (experimental)

WHAT YOU NEED

GTA VI 1.0.2.1 for PC, Kerosene addon API 1.4 and ViceHook 0.40.0 with ViceLuau.
ViceHook hosts the two companion plugins. The pose plugin comes with Open Mic.
Choose a folder without another copy of Open Mic or VI Emotes.

INSTALL

1. Close the game. Find the folder containing Kerosene.asi, ViceHook.dll and ViceLuau.asi for your launcher.
2. Copy OpenMic.asi, festival.asi and OpenMicPose.asi there. Merge plugins and scripts into the same folder.
   Keep plugins\vi-emotes-pose.asi in its subfolder. The plugin locates the band's movements relative to that file.
3. Repeat for any other launcher you use. Each installation keeps its own scores and settings.

PLAY

In free roam, stand on foot at a purple stage marker or on flat, open ground.
Choose Kerosene > Addons > Open Mic > Choose a song, then close Kerosene.
Leave closes the list or ends the show. Show stages toggles the map markers.
While playing, a transparent window draws the scrolling notes to the audio clock. It hides on focus loss.
If unavailable, the script draws the notes. In ViceHook.log, HUD counts script updates and notes counts layer submissions.

                   Controller                            Keyboard
Lanes              L2, L1, R1, R2                        D, F, J, K
Overdrive          Cross, Circle, Square or Triangle     Space
Pause or leave     Hold D-pad down                       Hold Delete

Open Mic reads radio songs from your own game. The zip contains the charts and crowd sounds.
The menus use Simplified Chinese on Chinese Windows and English elsewhere. Track and artist names stay original.
ViceLuau uses scalable system fonts with Chinese fallback. The selected row uses dark heart and star glyphs.
Map markers are purple. The microphone graphic appears at the stage.
After reloading plugins in ViceHook, restart the game to re-enable the pose plugin.
If the list stays closed, check ViceHook.log for Open Mic, festival and ViceLuau messages.

REMOVE

If the game closed during a song, start it again once with the mod installed to restore the game volume.
Close the game. Remove the three ASIs you copied, plugins\vi-emotes-pose.asi and plugins\vi-emotes-pose.ini.
Remove scripts\festival.luau, scripts\festival and the files from this zip under scripts\lib\festival_*
and scripts\vi_emotes\poses\fest-*. Keep scripts\.data for your scores and settings.

CREDITS

See scripts\festival\CREDITS.txt.
Open Mic is a fan project. It is not made, supported or approved by Rockstar Games or Take-Two Interactive.
