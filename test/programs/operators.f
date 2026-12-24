      INTEGER*1 I1,J1
      INTEGER*2 I2
      INTEGER I4,J,K
      INTEGER*8 I8
      REAL X
      COMPLEX C
      DOUBLE PRECISION D
      I1=100
      J1=100
      PRINT *,I1+J1,I1*J1,-I1,I1+1,I1*I1
      I1=-128
      PRINT *,-I1,I1/J1,I1**2,I1**J1
      I2=30000
      PRINT *,I2+I2,I2*2,I2*I2
      I4=2147483647
      J=2147483647
      PRINT *,I4+J,I4*J,I4-(-J)
      I8=2147483647+1
      PRINT *,I8
      X=2147483647+1
      PRINT *,X
      I8=(2147483647+1)/2
      PRINT *,I8
      I8=2147483647*2+1_8
      PRINT *,I8
      I8=2147483647
      I8=I8+2147483647+1
      PRINT *,I8
      I8=I4+(2147483647+1)
      PRINT *,I8
      D=2147483647+1
      PRINT *,D
      J=0
      K=-1
      PRINT *,2**K,(-1)**K,1**K,J**0,(-1)**(-2),2**(-1)
      I4=3
      PRINT *,I4**20,I4**40,I4**2,I4**K
      X=3
      PRINT *,X**K,X**2,X**0.5,I4**0.5,X**I4,2.0**0.5,X**(-3)
      D=3
      PRINT *,D**K,D**0.5,D**I4,D**0.1D0,X**0.1D0
      C=(1.,2.)
      PRINT *,C**2,C**3,C**K,C**0.5,C**C,C**10,C**(-3)
      PRINT *,C*C,C/(3.,4.),C/3,3/C,C+1,C-1D0,1-C
      PRINT *,7/2,-7/2,7/(-2),1/3.,1D0/3
      PRINT *,1.1**10,1.1D0**10,1.1**0.3,(1.1,0.3)*(1.7,.9),
     1(1.1,.3)/(1.7,.9),(1.1,0.3)**3
      X=1.1
      D=1.1D0
      C=(1.1,.3)
      PRINT *,X**10,D**10,X**0.3,C*(1.7,.9),C/(1.7,.9),C**3
      END
