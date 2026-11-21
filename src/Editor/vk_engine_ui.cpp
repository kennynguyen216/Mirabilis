#include "vk_engine.h"

#include <vk_initializers.h>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_vulkan.h"

void VulkanEngine::init_imgui()
{
	// 1: create descriptor pool for IMGUI
	//  the size of the pool is very oversize, but it's copied from imgui demo
	//  itself.
	VkDescriptorPoolSize pool_sizes[] = { { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
		{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
		{ VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
		{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
		{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
		{ VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 } };

	VkDescriptorPoolCreateInfo pool_info = {};
	pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
	pool_info.maxSets = 1000;
	pool_info.poolSizeCount = (uint32_t)std::size(pool_sizes);
	pool_info.pPoolSizes = pool_sizes;

	VkDescriptorPool imguiPool;
	VK_CHECK(vkCreateDescriptorPool(_device, &pool_info, nullptr, &imguiPool));

	// 2: initialize imgui library

	// this initializes the core structures of imgui
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	// Start the editor with its own layout instead of inheriting the scattered
	// windows saved by the old in-game debug UI.
	io.IniFilename = "mirabilis_editor.ini";

	ImGui::StyleColorsDark();
	ImGuiStyle& style = ImGui::GetStyle();
	style.WindowPadding = ImVec2(10.0f, 8.0f);
	style.FramePadding = ImVec2(7.0f, 4.0f);
	style.ItemSpacing = ImVec2(8.0f, 6.0f);
	style.WindowRounding = 4.0f;
	style.FrameRounding = 4.0f;
	style.GrabRounding = 4.0f;
	style.TabRounding = 4.0f;
	style.ScrollbarRounding = 4.0f;
	style.ScrollbarSize = 10.0f;
	style.WindowBorderSize = 1.0f;
	style.FrameBorderSize = 1.0f;

	// Neutral greys with one blue accent, the same palette as the
	// FirstPrinciples editor (itself modeled on the Unreal 5 dark theme).
	const auto hex = [](unsigned rgb, float alpha = 1.0f) {
		return ImVec4(((rgb >> 16) & 0xff) / 255.0f, ((rgb >> 8) & 0xff) / 255.0f, (rgb & 0xff) / 255.0f, alpha);
	};
	const ImVec4 recessed = hex(0x0f0f0f), background = hex(0x151515), panel = hex(0x242424),
		header = hex(0x2f2f2f), control = hex(0x383838), hover = hex(0x575757),
		accent = hex(0x0070e0), selection = hex(0x1d4f8a);
	ImVec4* c = style.Colors;
	c[ImGuiCol_Text] = hex(0xc0c0c0);
	c[ImGuiCol_TextDisabled] = hex(0x5a5a5a);
	c[ImGuiCol_WindowBg] = panel;
	c[ImGuiCol_ChildBg] = hex(0x000000, 0.0f);
	c[ImGuiCol_PopupBg] = hex(0x1a1a1a);
	c[ImGuiCol_Border] = control;
	c[ImGuiCol_FrameBg] = recessed;
	c[ImGuiCol_FrameBgHovered] = hex(0x1f1f1f);
	c[ImGuiCol_FrameBgActive] = hex(0x1a1a1a);
	c[ImGuiCol_TitleBg] = background;
	c[ImGuiCol_TitleBgActive] = background;
	c[ImGuiCol_TitleBgCollapsed] = background;
	c[ImGuiCol_MenuBarBg] = background;
	c[ImGuiCol_ScrollbarBg] = hex(0x000000, 0.0f);
	c[ImGuiCol_ScrollbarGrab] = hex(0x4a4a4a);
	c[ImGuiCol_ScrollbarGrabHovered] = hex(0x6a6a6a);
	c[ImGuiCol_ScrollbarGrabActive] = hex(0x6a6a6a);
	c[ImGuiCol_CheckMark] = accent;
	c[ImGuiCol_SliderGrab] = hover;
	c[ImGuiCol_SliderGrabActive] = accent;
	c[ImGuiCol_Button] = control;
	c[ImGuiCol_ButtonHovered] = hover;
	c[ImGuiCol_ButtonActive] = recessed;
	c[ImGuiCol_Header] = header;
	c[ImGuiCol_HeaderHovered] = control;
	c[ImGuiCol_HeaderActive] = selection;
	c[ImGuiCol_Separator] = control;
	c[ImGuiCol_SeparatorHovered] = accent;
	c[ImGuiCol_SeparatorActive] = accent;
	c[ImGuiCol_ResizeGrip] = control;
	c[ImGuiCol_ResizeGripHovered] = accent;
	c[ImGuiCol_ResizeGripActive] = accent;
	c[ImGuiCol_Tab] = background;
	c[ImGuiCol_TabHovered] = hex(0x1f1f1f);
	c[ImGuiCol_TabSelected] = panel;
	c[ImGuiCol_TabSelectedOverline] = accent;
	c[ImGuiCol_TabDimmed] = background;
	c[ImGuiCol_TabDimmedSelected] = panel;
	c[ImGuiCol_TabDimmedSelectedOverline] = control;
	c[ImGuiCol_DockingPreview] = hex(0x0070e0, 0.5f);
	c[ImGuiCol_DockingEmptyBg] = recessed;
	c[ImGuiCol_TableHeaderBg] = header;
	c[ImGuiCol_TableBorderStrong] = control;
	c[ImGuiCol_TableBorderLight] = hex(0x2a2a2a);
	c[ImGuiCol_TableRowBgAlt] = hex(0xffffff, 0.02f);
	c[ImGuiCol_TextSelectedBg] = hex(0x0070e0, 0.6f);
	c[ImGuiCol_DragDropTarget] = accent;
	c[ImGuiCol_NavCursor] = accent;

	// this initializes imgui for SDL
	ImGui_ImplSDL2_InitForVulkan(_window);

	// this initializes imgui for Vulkan
	ImGui_ImplVulkan_InitInfo init_info = {};
	init_info.ApiVersion = VK_API_VERSION_1_3;
	init_info.Instance = _instance;
	init_info.PhysicalDevice = _chosenGPU;
	init_info.Device = _device;
	init_info.QueueFamily = _graphicsQueueFamily;
	init_info.Queue = _graphicsQueue;
	init_info.DescriptorPool = imguiPool;
	init_info.MinImageCount = 2;
	init_info.ImageCount = static_cast<uint32_t>(_swapchainImages.size());
	init_info.UseDynamicRendering = true;

	//dynamic rendering parameters for imgui to use
	init_info.PipelineInfoMain.PipelineRenderingCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
	init_info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
	init_info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &_swapchainImageFormat;
	init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

	ImGui_ImplVulkan_Init(&init_info);
	// The modern Vulkan backend uploads the font texture automatically during
	// its first NewFrame call.

	// add the destroy the imgui created structures
	_mainDeletionQueue.push_function([=]() {
		ImGui_ImplVulkan_Shutdown();
		ImGui_ImplSDL2_Shutdown();
		ImGui::DestroyContext();
		vkDestroyDescriptorPool(_device, imguiPool, nullptr);
	});
}

void VulkanEngine::draw_imgui(VkCommandBuffer cmd, VkImageView targetImageView)
{
	VkRenderingAttachmentInfo colorAttachment = vkinit::attachment_info(
		targetImageView, nullptr, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
	VkRenderingInfo renderInfo = vkinit::rendering_info(
		_swapchainExtent, &colorAttachment, nullptr);

	vkCmdBeginRendering(cmd, &renderInfo);
	ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
	vkCmdEndRendering(cmd);
}

