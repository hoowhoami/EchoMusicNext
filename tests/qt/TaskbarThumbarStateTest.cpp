#include "TaskbarThumbarState.h"
#include <QtTest>
using namespace EchoMusic;

// Explorer reports a thumbnail toolbar click as WM_COMMAND on the host window
// and only accepts the buttons for a window that has a taskbar button. The two
// halves are pinned here because each was wrong in a way that only shows up on
// a real taskbar: Windows 10 hands the click over with the toolbar control in
// lParam, where Windows 11 leaves it null, and Qt reports the window visible
// before the native show, ahead of the button.
class TaskbarThumbarStateTest : public QObject
{
    Q_OBJECT
private slots:
    void shellContractValuesArePinned();
    void clickIsDecodedFromTheNotification();
    void menuAndAcceleratorCommandsAreNotClicks();
    void otherMessagesAreNotClicks();
    void idsOutsideTheToolbarAreNotClicks();
    void buttonsWaitForTheTaskbarButton();
    void firstPushAfterTheButtonIsCreatedAdds();
    void differentButtonCountAdds();
    void refusedAddIsRetriedFromScratch();
    void refusedUpdateIsRetriedFromScratch();
    void recreatedButtonAddsAgain();
    void detachWaitsForTheNextButton();

private:
    static quintptr clickWparam(unsigned id)
    {
        return (quintptr(TaskbarThumbarClicked) << 16) | quintptr(id);
    }
};

void TaskbarThumbarStateTest::shellContractValuesArePinned()
{
    // The adapter checks these against WM_COMMAND and THBN_CLICKED; here they
    // are pinned for the platforms that build without the Windows SDK.
    QCOMPARE(TaskbarThumbarCommand, 0x0111u);
    QCOMPARE(TaskbarThumbarClicked, 0x1800u);
    QCOMPARE(TaskbarThumbarIdBase, 0xec00u);
}

void TaskbarThumbarStateTest::clickIsDecodedFromTheNotification()
{
    // Windows 10: lParam is the toolbar control. Windows 11: lParam is null.
    // Neither reaches the decoding, which reads the message and wParam only.
    for (unsigned offset = 0; offset < 4; ++offset) {
        const auto id = TaskbarThumbarIdBase + offset;
        QCOMPARE(taskbarThumbarClickId(TaskbarThumbarCommand, clickWparam(id)), int(id));
    }
    // The last reserved id is still a toolbar button.
    const unsigned last = TaskbarThumbarIdBase + TaskbarThumbarIdCount - 1;
    QCOMPARE(taskbarThumbarClickId(TaskbarThumbarCommand, clickWparam(last)), int(last));
    // Nothing above the two low words takes part in the decoding.
    if constexpr (sizeof(quintptr) >= 8) {
        QCOMPARE(taskbarThumbarClickId(TaskbarThumbarCommand,
                                       clickWparam(TaskbarThumbarIdBase) | quintptr(1) << 40),
                 int(TaskbarThumbarIdBase));
    }
}

void TaskbarThumbarStateTest::menuAndAcceleratorCommandsAreNotClicks()
{
    // A menu reports its command with the notification 0 and an accelerator
    // with 1; neither is a toolbar button, whatever the id.
    for (const auto notification : {0u, 1u}) {
        const auto wparam = (quintptr(notification) << 16) | quintptr(TaskbarThumbarIdBase);
        QCOMPARE(taskbarThumbarClickId(TaskbarThumbarCommand, wparam), -1);
    }
}

void TaskbarThumbarStateTest::otherMessagesAreNotClicks()
{
    // WM_SYSCOMMAND shares its shape with WM_COMMAND but is not a click.
    QCOMPARE(taskbarThumbarClickId(0x0112u, clickWparam(TaskbarThumbarIdBase)), -1);
    QCOMPARE(taskbarThumbarClickId(0u, clickWparam(TaskbarThumbarIdBase)), -1);
}

void TaskbarThumbarStateTest::idsOutsideTheToolbarAreNotClicks()
{
    // The window's own commands stay with the window.
    QCOMPARE(taskbarThumbarClickId(TaskbarThumbarCommand, clickWparam(TaskbarThumbarIdBase - 1)),
             -1);
    QCOMPARE(taskbarThumbarClickId(TaskbarThumbarCommand,
                                   clickWparam(TaskbarThumbarIdBase + TaskbarThumbarIdCount)),
             -1);
}

void TaskbarThumbarStateTest::buttonsWaitForTheTaskbarButton()
{
    // Qt reports the window visible before the native show, and Explorer
    // refuses buttons for a window that has no taskbar button yet.
    TaskbarThumbarRegistration registration;
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Wait);
}

void TaskbarThumbarStateTest::firstPushAfterTheButtonIsCreatedAdds()
{
    TaskbarThumbarRegistration registration;
    registration.buttonCreated();
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Add);
    registration.settle(4, true);
    // A playback state change replaces the set in place.
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Update);
}

void TaskbarThumbarStateTest::differentButtonCountAdds()
{
    // Explorer holds a fixed set, so another number of buttons is a new set.
    TaskbarThumbarRegistration registration;
    registration.buttonCreated();
    registration.settle(4, true);
    QCOMPARE(registration.plan(3), TaskbarThumbarRegistration::Action::Add);
}

void TaskbarThumbarStateTest::refusedAddIsRetriedFromScratch()
{
    TaskbarThumbarRegistration registration;
    registration.buttonCreated();
    registration.settle(4, false);
    // Nothing reached Explorer, so the next push starts over.
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Add);
    // An update accepted after the refused add leaves Explorer holding the set.
    registration.settle(4, true);
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Update);
}

void TaskbarThumbarStateTest::refusedUpdateIsRetriedFromScratch()
{
    TaskbarThumbarRegistration registration;
    registration.buttonCreated();
    registration.settle(4, true);
    registration.settle(4, false);
    // The set Explorer holds is unknown after a refused update.
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Add);
}

void TaskbarThumbarStateTest::recreatedButtonAddsAgain()
{
    // Hidden to the tray and back: the toolbar goes with the old button, and
    // Explorer reports a new one.
    TaskbarThumbarRegistration registration;
    registration.buttonCreated();
    registration.settle(4, true);
    registration.buttonCreated();
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Add);
}

void TaskbarThumbarStateTest::detachWaitsForTheNextButton()
{
    TaskbarThumbarRegistration registration;
    registration.buttonCreated();
    registration.settle(4, true);
    registration.reset();
    QCOMPARE(registration.plan(4), TaskbarThumbarRegistration::Action::Wait);
}

QTEST_MAIN(TaskbarThumbarStateTest)
#include "TaskbarThumbarStateTest.moc"
