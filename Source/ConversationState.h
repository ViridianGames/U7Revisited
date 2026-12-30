#ifndef _ConversationState_H_
#define _ConversationState_H_

#include "Geist/State.h"
#include <list>
#include <deque>
#include <array>
#include <math.h>

#include "U7Gump.h"
#include "U7GumpNumberBar.h"

class ParticleSystem;
class Gui;
class GuiElement;
class GuiManager;

class ConversationState : public State
{
public:
	enum class ConversationStepType
	{
		STEP_ADD_DIALOGUE = 0,
		STEP_CHANGE_PORTRAIT,
		STEP_SECOND_SPEAKER,
		STEP_MULTIPLE_CHOICE,
		STEP_GET_PURCHASE_OPTION,
		STEP_GET_AMOUNT_FROM_NUMBER_BAR,
		STEP_END_CONVERSATION,
	};

	struct ConversationStep
	{
		ConversationStepType type;
		std::string dialog;
		std::vector<std::string> answers;
		std::vector<int> data;
		int npcId;
		int frame;
		// Spoken dialogue: the whole text of the call, on its first page only, and who says it.
		std::string voiceText;
		std::string voiceSpeaker;
		bool voiced = false;
	};

	ConversationState()
		: m_Gui(nullptr)
		, m_npcId(-1)
		, m_npcFrame(0)
		, m_secondSpeakerId(-1)
		, m_secondSpeakerFrame(0)
	{
	}

	~ConversationState();

	virtual void Init(const std::string& configfile);
	virtual void Shutdown();
	virtual void Update();
	virtual void Draw();

	virtual void OnEnter();
	virtual void OnExit();

	void SetNPC(int npcId, int frame = 0)
	{
		m_npcId = npcId;
		m_npcFrame = frame;
		m_mainNpcId = npcId;
		m_mainNpcFrame = frame;
		m_queueSpeakerId = npcId;
	}

	// reset_conv_face: back to the NPC the conversation was started with.
	void ResetToMainSpeaker()
	{
		ConversationStep step;
		step.type = ConversationStepType::STEP_CHANGE_PORTRAIT;
		step.dialog = "";
		step.npcId = m_mainNpcId;
		step.frame = m_mainNpcFrame;
		AddStep(step);
	}

	void AddStep(ConversationStep step);

	// Pages that fit the main dialogue panel. One entry when the text already fits.
	// A break is moved back to the start of a sentence that would not finish
	// on the current page. A sentence longer than the panel still breaks mid-sentence.
	static std::vector<std::string> SplitDialogueToFit(const std::string& text);
	void AddAnswers(std::vector<std::string> answers);
	void RemoveAnswer(std::string answer);
	void ClearAnswers() { m_answers.clear(); }
	void GetAnswers(const std::string& func_name);
	void SetAnswer(const std::string& func_name, const std::string& answer);
	// Where to point to pick an answer, in interface coordinates. False if it isn't.
	bool GetAnswerSpot(const std::string& answer, Vector2& spot) const;
	// Usecode push_answers / pop_answers: a stack, so a question asked inside
	// another (an examination inside a conversation) gets back the right list.
	void SaveAnswers();
	void RestoreAnswers();
	void PopSavedAnswers();
	void SetLuaFunction(const std::string& func_name) { m_luaFunction = func_name; }

	void SelectYesNo(bool yes);
	void ReturnMultipleChoice(std::string choice);
	void ReturnGetPurchaseOption(int option);
	void ReturnAmountFromNumberBar(int amount);

	void EraseTopStep();
	// After resuming the script: if it has returned or aborted, it can take no
	// more answers, so drop them and let Update close once its last lines are read.
	void CheckScriptEnded();

	Gui* m_Gui;

	std::unique_ptr<GumpNumberBar> m_GumpNumberBar;

	int m_npcId;
	int m_npcFrame;
	int m_mainNpcId = 0;     // who the conversation was started with
	int m_mainNpcFrame = 0;
	int m_queueSpeakerId = 0;  // whose portrait the last queued step leaves up
	int m_secondSpeakerId;
	int m_secondSpeakerFrame;

	bool m_answerPending = false;
	bool m_waitingForAnswer = false;
	bool m_numberBarPending = false;

	std::vector<std::string> m_answers;
	std::vector<std::vector<std::string>> m_savedAnswers;
	std::string m_currentDialogue;
	std::string m_secondSpeakerDialogue;

	std::string m_luaFunction;

	std::vector<ConversationStep> m_steps;

	bool m_scriptFinished = false;
	bool m_scriptEnded = false;
	bool m_conversationActive = false;
	bool m_secondSpeakerActive = false;
};

#endif
