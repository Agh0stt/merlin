#include "wizard.h"

int main(void)
{
    MerlinWizard *wizard;
    int include_icon;
    int install_choice;
    int shortcut_choice;
    int result;
    const char *destination;

    wizard = CreateNewWizard("Merlin Application Setup");
    if (wizard == 0) {
        puts("Could not allocate the setup wizard.");
        return 1;
    }
    if (WizardSetWelcome(wizard, "Install the Merlin sample app",
        "This XINS installer demonstrates the reusable Merlin wizard SDK. "
        "It can install the built-in Hello program into your home directory "
        "or create a desktop shortcut." ) < 0 ||
        WizardSetLicense(wizard,
        "MerlinOS sample installer\n\n"
        "This demonstration copies the existing /bin/hello.xf program. "
        "It does not download or modify system files.\n\n"
        "Choose whether to install a home copy or add a shortcut, then Finish.",
        1) < 0) {
        WizardDestroy(wizard);
        puts("Could not configure the setup wizard.");
        return 1;
    }

    include_icon = WizardAddCheckbox(wizard,
        "Add the installed program to the desktop", 1);
    install_choice = WizardAddRadio(wizard,
        "Install a copy in /home", 1, 1);
    shortcut_choice = WizardAddRadio(wizard,
        "Create a shortcut to the built-in program", 1, 0);
    if (include_icon < 0 || install_choice < 0 || shortcut_choice < 0 ||
        WizardAddTextField(wizard, "Install path",
            "/home/hello-installed.xf", 32) < 0 ||
        WizardSetButtonLabels(wizard, "Back", "Next", "Cancel", "Install") < 0) {
        WizardDestroy(wizard);
        puts("Could not configure installer options.");
        return 1;
    }

    result = WizardRun(wizard);
    if (result == 1) {
        if (WizardGetRadio(wizard, 1) == install_choice) {
            destination = WizardGetText(wizard, 3);
            if (destination == 0 || merlin_fs_type(destination) != -1) {
                puts("Install stopped: destination already exists or is invalid.");
                WizardDestroy(wizard);
                return 1;
            }
            if (merlin_fs_copy("/bin/hello.xf", destination) != 1) {
                puts("Install failed: could not copy /bin/hello.xf.");
                WizardDestroy(wizard);
                return 1;
            }
            if (WizardGetCheckbox(wizard, (unsigned int)include_icon) == 1 &&
                merlin_desktop_add_icon(destination) < 0) {
                puts("Installed, but could not add the desktop shortcut.");
                WizardDestroy(wizard);
                return 1;
            }
            puts("Installed the Hello sample into your home directory.");
        } else if (WizardGetRadio(wizard, 1) == shortcut_choice) {
            if (merlin_desktop_add_icon("/bin/hello.xf") < 0) {
                puts("Could not create the desktop shortcut.");
                WizardDestroy(wizard);
                return 1;
            }
            puts("Created a desktop shortcut to Hello.");
        } else {
            puts("Choose an install option before finishing.");
            WizardDestroy(wizard);
            return 1;
        }
    } else if (result == 0) {
        puts("Setup cancelled.");
    } else {
        puts("The setup wizard could not open its application window.");
    }
    WizardDestroy(wizard);
    return result == 1 ? 0 : 1;
}
