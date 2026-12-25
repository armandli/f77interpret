C     Formats in variables: CHARACTER, arrays and assigned labels.
      PROGRAM RUNFMT
      CHARACTER*20 F, G(3)
      CHARACTER*2 W
      REAL A(3)
      INTEGER H(3)
      REAL*8 HD(2)
      DATA A / 1.0, 2.5, -3.75 /
      DATA H / 4H(I3,, 4H 1X,, 4HI4) /
      DATA HD / 8H(1X,F6.2, 8H,F9.1)   /
      F = '(3F8.2)'
      WRITE (*, F) A
      DO 10 I = 6, 12, 2
         WRITE (W, '(I2)') I
         WRITE (*, '(3F' // W // '.2)') A
 10   CONTINUE
      G(1) = '(1X, A,'
      G(2) = 'F7.3,'
      G(3) = 'I5) ignored'
      WRITE (*, G) 'whole', 1.5, 7
      G(2) = '(1X, I3, $)'
      WRITE (*, G(2)) 1, 2, 3
      WRITE (*, '(A)') ' .'
      WRITE (*, H) 12, 34
      WRITE (*, H(1)) 56, 78
      WRITE (*, HD) 1.0, 2.0
      ASSIGN 20 TO IFMT
      WRITE (*, IFMT) 5
      ASSIGN 30 TO IFMT
      WRITE (*, IFMT) 5
      PRINT IFMT, 6
 20   FORMAT (' twenty', I3)
 30   FORMAT (' thirty', I3)
      F = '(2X, I4, F6.1,)'
      WRITE (*, F) 1, 2.0
      CALL SUB(H, 3, '(I2, A)')
      END

      SUBROUTINE SUB(H, N, F)
      INTEGER H(N)
      CHARACTER*(*) F
      WRITE (*, H) 1, 2
      WRITE (*, F) 3, 'sub'
      END
