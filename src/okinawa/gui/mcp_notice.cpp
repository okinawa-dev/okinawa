#include "mcp_notice.hpp"
#include "gui.hpp"
#include "gui_layer.hpp"
#include "gui_text.hpp"
#include <string>

// Just over the input notice, and like it under the console, which is the
// one thing that has to stay readable on top of everything.
static const int MCP_NOTICE_ORDER = 901;
// The input notice's height, so the two read as the same kind of line.
static const float MCP_NOTICE_CELLS  = 0.7f;
static const float MCP_NOTICE_MARGIN = 0.5f;

// Plain literals, not std::strings: a string built before main can throw
// where nothing can catch it.
static const char *const MCP_NOTICE_LAYER = "ok-mcp-notice";
static const char *const MCP_NOTICE_TEXT  = "ok_mcp_notice_line";

// Soft red: something asked for is not working.
static const float MCP_NOTICE_R = 1.0f;
static const float MCP_NOTICE_G = 0.45f;
static const float MCP_NOTICE_B = 0.4f;

// What to say; empty while there is nothing to say. Only the loop thread
// shows, hides and draws it.
static std::string noticeText;

void OkMcpNotice::show(const std::string &text) {
  noticeText = text;
}

void OkMcpNotice::hide() {
  noticeText.clear();
}

/**
 * @brief Show or hide the notice, and word it for this frame.
 *
 * Built the first time it is needed rather than at start-up: an
 * application whose server starts never pays for the layer.
 */
void OkMcpNotice::update() {
  OkGuiLayer *layer = OkGui::getLayer(MCP_NOTICE_LAYER);
  if (noticeText.empty()) {
    if (layer != nullptr) {
      layer->setVisible(false);
    }
    return;
  }
  if (layer == nullptr) {
    layer            = OkGui::addLayer(MCP_NOTICE_LAYER, MCP_NOTICE_ORDER);
    OkGuiText *built = new OkGuiText(MCP_NOTICE_TEXT);
    built->setGridAnchor(OK_GUI_ANCHOR_TOP_RIGHT);
    built->setGridHeight(MCP_NOTICE_CELLS);
    built->setTextColor(MCP_NOTICE_R, MCP_NOTICE_G, MCP_NOTICE_B, 1.0f);
    layer->addItem(built);
  }
  layer->setVisible(true);

  OkGuiText *line =
      static_cast<OkGuiText *>(layer->getItemByName(MCP_NOTICE_TEXT));
  if (line == nullptr) {
    return;
  }
  line->setText(noticeText);
  // Grid axes keep the engine's (X+ right, Y+ up), so from the top right
  // corner the line sits at negative X and negative Y.
  line->setGridPosition(-(MCP_NOTICE_MARGIN + line->getGridWidth() * 0.5f),
                        -(MCP_NOTICE_MARGIN + MCP_NOTICE_CELLS * 0.5f));
}

/**
 * @brief Drop the notice's UI, if it was ever built.
 */
void OkMcpNotice::shutdown() {
  OkGui::removeLayer(MCP_NOTICE_LAYER);
}
